"""Continuous Kane & Lynch 2 VR recording, with global start/stop hotkeys."""
import argparse
import ctypes as C
import json
import hashlib
from datetime import datetime
from pathlib import Path
import math
import queue
import sys
import traceback
import os
import re
from typing import NamedTuple
import shutil
import struct
import subprocess
import tempfile
import threading
import time
import wave

RECORDING_SIZE = (1920, 1080)
RECORDING_MAGIC, RECORDING_VERSION = 0x52324C4B, 1
RECORDING_MAX_WIDTH, RECORDING_MAX_HEIGHT = 2048, 1536
RECORDING_MAP_SIZE = 128 + RECORDING_MAX_WIDTH * RECORDING_MAX_HEIGHT * 4


def active_package_path(package):
    package = Path(package).resolve()
    root = package.parent if package.name.startswith('dist-kane-lynch2-vr-') else package
    return root / 'KaneLynch2VR-recorder-active-status.json'


def publish_active_package(args):
    # A successful native launch supplies the qualified PID. Opening another
    # settings window alone must not redirect an ongoing game's hotkeys.
    if not args.game_pid:
        return
    path = active_package_path(args.package)
    path.parent.mkdir(parents=True, exist_ok=True)
    stage = path.with_suffix(f'.{os.getpid()}.tmp')
    stage.write_text(json.dumps(dict(package=str(args.package), output=str(args.output_directory),
                                    gamePid=args.game_pid)), encoding='utf-8')
    os.replace(stage, path)


class Frame(NamedTuple):
    width: int
    height: int
    pixels: bytes | bytearray
    fov: tuple
    kind: int


class CompositorFrames:
    """Own the opt-in recorder request; the host publishes the complete VR view.

    This is separate from the read-only game transport. It never writes to a
    game/host mapping and never takes ownership of an existing recording.
    """
    def __init__(self, kernel, pid, eye, fps):
        self.kernel, self.pid, self.eye, self.fps = kernel, pid, eye, fps
        self.handle = self.address = None
        self.last_error = 0
        self.last_frame = None
        self.buffers = [bytearray(), bytearray()]
        self.write_buffer = 0
        self.stop_event = threading.Event()
        self.thread = None
        kernel.GetTickCount.argtypes = []
        kernel.GetTickCount.restype = C.c_uint32
        kernel.CreateFileMappingW.argtypes = [C.c_void_p, C.c_void_p, C.c_uint32,
            C.c_uint32, C.c_uint32, C.c_wchar_p]
        kernel.CreateFileMappingW.restype = C.c_void_p
        deadline = time.monotonic() + 3
        while True:
            self.handle = kernel.CreateFileMappingW(C.c_void_p(-1), None, 4, 0,
                RECORDING_MAP_SIZE, f'Local\\KaneLynch2VR-Recording-{pid}')
            if not self.handle:
                raise C.WinError(C.get_last_error())
            if C.get_last_error() != 183:
                break
            kernel.CloseHandle(self.handle)
            self.handle = None
            if time.monotonic() >= deadline:
                raise RuntimeError('A recorder is already attached to this game; wait for it to finish.')
            time.sleep(.05)  # Previous host may still be releasing a stopped request.
        self.address = kernel.MapViewOfFile(self.handle, 0xF001F, 0, 0, RECORDING_MAP_SIZE)
        if not self.address:
            self.close()
            raise C.WinError(C.get_last_error())
        C.memmove(self.address, struct.pack('<4I', RECORDING_MAGIC, RECORDING_VERSION,
            RECORDING_MAP_SIZE, pid), 16)
        # Optional reader demand, independent of the controller heartbeat.
        # Older hosts ignore these reserved words.
        C.memmove(self.address + 48, struct.pack('<3I', 0x444D4E44, kernel.GetTickCount(), 0x43465231), 12)
        self.publish_request()
        self.thread = threading.Thread(target=self.heartbeat, daemon=True)
        self.thread.start()

    def publish_request(self, stopping=False):
        base = self.address
        sequence = C.c_uint32.from_address(base + 16).value
        C.c_uint32.from_address(base + 16).value = (sequence + 1) & 0xffffffff
        C.memmove(base + 20, struct.pack('<7I', 0 if stopping else self.kernel.GetTickCount(),
            os.getpid(), self.eye, self.fps, *RECORDING_SIZE, 0), 28)
        C.c_uint32.from_address(base + 16).value = (sequence + 2) & 0xffffffff

    def heartbeat(self):
        while not self.stop_event.wait(.25):
            self.publish_request()

    def read(self):
        base = self.address
        C.c_uint32.from_address(base + 52).value = self.kernel.GetTickCount()
        for _ in range(3):
            sequence = C.c_uint32.from_address(base + 64).value
            if not sequence or sequence & 1:
                continue
            host, tick, error, kind, width, height, stride = struct.unpack('<2Ii4I', C.string_at(base + 68, 28))
            frame_id = C.c_uint64.from_address(base + 96).value
            fov = struct.unpack('<4f', C.string_at(base + 112, 16))
            valid = (not error and frame_id and kind in (1, 2, 3, 4) and
                     (width, height) == RECORDING_SIZE and stride == width * 4)
            signature = host, sequence, frame_id, kind, tick
            fresh = host and tick and ((self.kernel.GetTickCount() - tick) & 0xffffffff) <= 2000
            valid = valid and fresh and signature != self.last_frame
            if valid:
                # Keep the previous frame intact until the producer sequence
                # is stable. Reuse both 1080p buffers instead of allocating one
                # per poll, and let the audio thread run during the copy.
                index = self.write_buffer
                if len(self.buffers[index]) != stride * height:
                    self.buffers[index] = bytearray(stride * height)
                pixels = self.buffers[index]
                C.memmove(C.addressof(C.c_char.from_buffer(pixels)), base + 128, len(pixels))
            if sequence != C.c_uint32.from_address(base + 64).value:
                continue
            if valid:
                self.write_buffer ^= 1
                self.last_frame = signature
            if fresh and error:
                if error == -92001:
                    raise RuntimeError('This Meta runtime lacks the recording mirror exports. See KaneLynch2VRHost.log.')
                if self.last_error != error:
                    print(f'VR recording source error {error}; holding the last frame until recovery.', flush=True)
                self.last_error = error  # Recoverable: keep the timeline and retry after loading.
            elif fresh and valid:
                if self.last_error:
                    print('VR recording source recovered.', flush=True)
                self.last_error = 0
            return bool(fresh), Frame(width, height, pixels, fov, kind) if fresh and valid else None
        return False, None

    def stop(self):
        self.stop_event.set()
        if self.thread:
            self.thread.join(timeout=1)
        if self.address and (not self.thread or not self.thread.is_alive()):
            self.publish_request(stopping=True)

    def close(self):
        self.stop()
        if self.address:
            self.kernel.UnmapViewOfFile(self.address)
            self.address = None
        if self.handle:
            self.kernel.CloseHandle(self.handle)
            self.handle = None


class SystemAudio(threading.Thread):
    """WASAPI loopback of the selected output; never records a microphone."""
    def __init__(self, path, device):
        # SoundCard initializes its module-wide COM library on the importing
        # thread. Keep that on main; the capture worker initializes COM itself.
        try:
            import soundcard
            import numpy
        except ImportError as error:
            raise RuntimeError('For system audio install: python -m pip install SoundCard') from error
        super().__init__(daemon=True)
        self.path, self.device = path, device
        self.ready, self.stop_event = threading.Event(), threading.Event()
        self.error, self.started, self.device_name = None, 0, ''

    def run(self):
        ole = C.OleDLL('ole32')
        initialized = False
        try:
            ole.CoInitializeEx(None, 0)
            initialized = True
            import soundcard as sc
            import numpy as np
            speaker = sc.get_speaker(self.device) if self.device else sc.default_speaker()
            if speaker is None:
                raise RuntimeError('No audio output device found.')
            self.device_name = speaker.name
            loopback = sc.get_microphone(speaker.id, include_loopback=True)
            with wave.open(str(self.path), 'wb') as wav:
                wav.setparams((2, 2, 48000, 0, 'NONE', 'not compressed'))
                with loopback.recorder(samplerate=48000, channels=2, blocksize=960) as recorder:
                    self.started = time.monotonic()
                    self.ready.set()
                    while not self.stop_event.is_set():
                        samples = recorder.record(numframes=4800)
                        wav.writeframesraw((np.clip(samples, -1, 1) * 32767).astype('<i2').tobytes())
        except Exception as error:
            self.error = str(error)
        finally:
            self.ready.set()
            if initialized:
                ole.CoUninitialize()

    def finish(self):
        self.stop_event.set()
        self.join(timeout=5)
        if self.is_alive() or self.error:
            raise RuntimeError(f'Audio capture failed: {self.error or "device did not stop"}; files: {self.path.parent}')


def encoder_args(encoder):
    if encoder == 'nvenc':
        return ['-c:v', 'h264_nvenc', '-preset', 'p3', '-bf', '0', '-rc-lookahead', '0',
                '-rc', 'vbr', '-cq', '18',
                '-b:v', '12M', '-maxrate', '24M', '-bufsize', '24M']
    return ['-c:v', 'libx264', '-preset', 'ultrafast', '-threads', '3', '-tune', 'zerolatency', '-crf', '19']


def select_encoder(ffmpeg, requested):
    """Probe the real driver, not just FFmpeg's compiled encoder list."""
    if requested == 'software':
        return 'software'
    probe = subprocess.run([ffmpeg, '-hide_banner', '-loglevel', 'error',
        '-f', 'lavfi', '-i', 'color=c=black:s=1920x1080:r=30', '-frames:v', '1',
        *encoder_args('nvenc'), '-pix_fmt', 'yuv420p', '-f', 'null', '-'],
        capture_output=True, timeout=20, creationflags=subprocess.CREATE_NO_WINDOW | subprocess.CREATE_NEW_PROCESS_GROUP)
    if probe.returncode == 0:
        return 'nvenc'
    reason = probe.stderr.decode(errors='replace').strip()
    if requested == 'nvenc':
        raise RuntimeError(f'NVIDIA hardware encoder unavailable: {reason}')
    print('NVIDIA encoder unavailable; using software H.264.', flush=True)
    return 'software'


def find_ffmpeg(software=False):
    if software:
        # VD's minimal binary provides NVENC but does not compile libx264.
        # Keep software encoding on the regular full FFmpeg installation.
        return shutil.which('ffmpeg')
    # Some old FFmpeg builds expose an NVENC API unsupported by new drivers.
    # An existing optional Streamer installation supplies another encoder;
    # discover its actual Windows program folders, without assuming a drive.
    for key in ('ProgramW6432', 'ProgramFiles', 'ProgramFiles(x86)'):
        value = os.environ.get(key)
        if not value or not Path(value).is_absolute():
            continue
        installed = Path(value) / 'Virtual Desktop Streamer' / 'ffmpeg.exe'
        if installed.is_file():
            return str(installed)
    return shutil.which('ffmpeg')


def verified_playback(pid, kernel):
    """Read the audio guard's current, verified WASAPI output ID."""
    handle = kernel.OpenFileMappingW(4, False, f'Local\\KaneLynch2VR-Playback-{pid}')
    if not handle:
        return ''
    try:
        address = kernel.MapViewOfFile(handle, 4, 0, 0, 512)
        if not address:
            return ''
        try:
            for _ in range(3):
                seq = C.c_uint32.from_address(address + 16).value
                if not seq or seq & 1:
                    continue
                data = C.string_at(address, 512)
                if C.c_uint32.from_address(address + 16).value != seq:
                    continue
                if struct.unpack_from('<4I', data) != (0x32414C50, 1, 512, pid):
                    return ''
                tick = struct.unpack_from('<I', data, 20)[0]
                if not tick or ((kernel.GetTickCount() - tick) & 0xffffffff) > 3500:
                    return ''
                device, end, _ = data[24:].partition(b'\0')
                return device.decode('utf-8') if end else ''
        except UnicodeDecodeError:
            return ''
        finally:
            kernel.UnmapViewOfFile(address)
    finally:
        kernel.CloseHandle(handle)
    return ''


def launcher_audio_device(pid, explicit, folder, kernel, wait_seconds=3):
    """Follow only this game's fresh, verified process audio route."""
    if explicit:
        return explicit
    playback = verified_playback(pid, kernel)
    if playback:
        return playback
    folder = Path(folder)
    candidates = [folder / 'KaneLynch2VR-audio-status.json']
    candidates.extend(folder.glob('dist-kane-lynch2-vr-*/KaneLynch2VR-audio-status.json'))
    if folder.name.startswith('dist-kane-lynch2-vr-'):
        candidates.append(folder.parent / 'KaneLynch2VR-audio-status.json')
    deadline = time.monotonic() + wait_seconds
    while True:
        pending = False
        for path in candidates:
            try:
                info = path.stat()
                age = time.time() - info.st_mtime
                # NTFS and the process wall clock can briefly disagree by a
                # few milliseconds immediately after a new status is written.
                if info.st_size > 65536 or not -.1 <= age <= 5:
                    continue
                state = json.loads(path.read_text(encoding='utf-8-sig'))
                if not isinstance(state, dict) or state.get('gamePid') != pid or state.get('phase') != 'running':
                    continue
                actual = state.get('device', '')
                if state.get('verified') is True and isinstance(actual, str) and actual.strip():
                    print('Audio follows the game: ' + actual, flush=True)
                    return actual
                pending = True
            except (OSError, ValueError, TypeError):
                continue
        if not pending or time.monotonic() >= deadline:
            return ''
        time.sleep(.1)


def video_pipe(command, log):
    """Use a bounded large pipe. The Windows default is tiny for an 8 MiB frame."""
    import msvcrt
    kernel = C.WinDLL('kernel32', use_last_error=True)
    reader, writer = C.c_void_p(), C.c_void_p()
    if not kernel.CreatePipe(C.byref(reader), C.byref(writer), None, 1024 * 1024):
        raise C.WinError(C.get_last_error())
    def take(handle, flags):
        fd = msvcrt.open_osfhandle(handle.value, flags | os.O_BINARY)
        handle.value = None  # owned by the file descriptor
        return fd
    try:
        with os.fdopen(take(reader, os.O_RDONLY), 'rb', buffering=0) as source:
            sink = os.fdopen(take(writer, os.O_WRONLY), 'wb')
            try:
                process = subprocess.Popen(command, stdin=source, stderr=log,
                    creationflags=subprocess.CREATE_NO_WINDOW | subprocess.CREATE_NEW_PROCESS_GROUP)
            except BaseException:
                sink.close()
                raise
            return process, sink
    finally:
        for handle in (reader, writer):
            if handle.value:
                kernel.CloseHandle(handle)


def prepare_pixels(width, height):
    # The IPC reader reuses two mutable buffers. Every queued image must own
    # its storage. Optional SIMD conversion also cuts pipe traffic by 62.5%.
    if (width, height) == RECORDING_SIZE:
        try:
            import cv2
            import numpy as np
        except (ImportError, OSError):
            pass
        else:
            cv2.setNumThreads(2)
            def pack(pixels):
                image = np.frombuffer(pixels, dtype=np.uint8).reshape(height, width, 4)
                return memoryview(cv2.cvtColor(image, cv2.COLOR_BGRA2YUV_I420)).cast('B')
            return 'yuv420p', pack, width * height * 3 // 2
    return 'bgra', bytes, width * height * 4


class VideoWriter(threading.Thread):
    """Own the pipe. Slot numbers come from capture time, never pipe latency."""
    def __init__(self, sink, fps, size):
        super().__init__(daemon=True)
        self.sink = sink
        # Lazy limit: 2.4 seconds at 60 Hz with I420, never over 432 MiB.
        self.pending = queue.Queue(maxsize=max(1, min(math.ceil(2.4 * fps), (432 << 20) // size)))
        self.end = threading.Event()
        self.total = self.written = self.peak = self.dropped = self.unique = 0
        self.max_write = 0.
        self.error = None

    def offer(self, slot, pixels):
        if self.error:
            raise self.error
        try:
            self.pending.put_nowait((slot, pixels))
            self.peak = max(self.peak, self.pending.qsize())
        except queue.Full:
            self.dropped += int(pixels is not None)

    def run(self):
        previous = None
        try:
            while True:
                try:
                    slot, pixels = self.pending.get(timeout=.03)
                except queue.Empty:
                    if not self.end.is_set() or not self.pending.empty():
                        continue
                    slot, pixels = self.total - 1, None
                    if self.written > slot or previous is None:
                        break
                while self.written <= slot:
                    if self.written == slot and pixels is not None:
                        previous = pixels
                        self.unique += 1
                    stamp = time.perf_counter()
                    if self.sink.write(previous) != len(previous):
                        raise OSError('Short write to video encoder')
                    self.max_write = max(self.max_write, time.perf_counter() - stamp)
                    self.written += 1
        except Exception as error:
            self.error = error
        finally:
            try:
                self.sink.close()
            except OSError as error:
                self.error = self.error or error


def record_clip(ffmpeg, output, frame, fps, seconds, read_frame, stop_requested,
                normalizer=None, audio_device='', no_audio=False, audio_factory=SystemAudio,
                encoder='software', capture_finished=None, recording_started=None, metrics=None):
    """Always finish captured frames, including after a device/pipe failure."""
    output = Path(output).resolve()
    if output.exists():
        raise RuntimeError(f'Output already exists: {output}. Choose another filename.')
    output.parent.mkdir(parents=True, exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix=output.stem + '-parts-', dir=output.parent))
    video, completed = work / 'video.mkv', work / 'completed.mp4'
    audio = process = None
    frames, warnings = 0, []
    published = False
    width, height = normalizer.output if normalizer else frame[:2]
    layout, pack, frame_size = prepare_pixels(width, height)
    log_path = output.with_suffix('.ffmpeg.log')
    with log_path.open('wb') as log:
        try:
            if not no_audio:
                audio = audio_factory(work / 'audio.wav', audio_device)
                audio.start()
                if not audio.ready.wait(timeout=10) or audio.error:
                    raise RuntimeError(f'Cannot start system audio: {audio.error or "timeout"}. Use --list-audio-devices or --audio-device.')
            # Use one continuous integer frame clock, including scene loads.
            native_size = (width, height) == RECORDING_SIZE
            filters = 'setsar=1' if native_size else (
                'scale=1920:1080:force_original_aspect_ratio=decrease,pad=1920:1080:(ow-iw)/2:(oh-ih)/2,setsar=1')
            process, sink = video_pipe([
                ffmpeg, '-hide_banner', '-loglevel', 'warning', '-n',
                '-filter_threads', '2', '-probesize', '32', '-analyzeduration', '0',
                '-f', 'rawvideo', '-pixel_format', layout, '-video_size', f'{width}x{height}',
                '-framerate', str(fps), '-i', 'pipe:0', '-an', '-vf', filters,
                *encoder_args(encoder), '-pix_fmt', 'yuv420p', str(video)
            ], log)
            writer = VideoWriter(sink, fps, frame_size)
            writer.start()
            audio_start = time.monotonic()
            started = last_frame = time.perf_counter()
            max_gap = 0.
            slot = missed = 0
            failure = None
            try:
                if recording_started:
                    recording_started()
                print(f'Recording -> {output}\nVideo: 1920x1080, {fps} FPS, {encoder}, {layout}. Audio: {audio.device_name if audio else "disabled"}', flush=True)
                while True:
                    stamp = time.perf_counter()
                    # A late source skips slots, never poll in a catch-up burst.
                    slot = max(slot, int((stamp - started) * fps)) if frames else 0
                    pixels = None
                    if frame is not None:
                        if not normalizer and frame[:2] != (width, height):
                            warnings.append('Raw eye resolution changed; saved the clip up to that point.')
                            break
                        pixels = pack(normalizer.transform(frame) if normalizer else frame.pixels)
                        max_gap = max(max_gap, stamp - last_frame)
                        last_frame = stamp
                        frames += 1
                    else:
                        missed += 1
                    writer.offer(slot, pixels)
                    slot += 1
                    deadline = started + slot / fps
                    time.sleep(max(0, deadline - time.perf_counter()))
                    if stop_requested() or (seconds and time.perf_counter() - started >= seconds):
                        break
                    if audio and audio.error:
                        raise RuntimeError(f'Audio capture stopped: {audio.error}')
                    frame = read_frame()
                    # A busy seqlock or a late submit is not a missing frame.
                    grace = deadline + min(.010, .60 / fps)
                    while frame is None and time.perf_counter() < grace:
                        time.sleep(.0008)
                        frame = read_frame()
            except KeyboardInterrupt:
                pass
            except Exception as error:
                failure = error
            finally:
                elapsed = time.perf_counter() - started
                max_gap = max(max_gap, started + elapsed - last_frame)
                writer.total = max(slot, round(elapsed * fps))
                writer.end.set()
                if audio:
                    audio.stop_event.set()
                if capture_finished:
                    capture_finished()
                writer.join(timeout=30)
                if writer.is_alive():
                    process.kill()
                    writer.join(timeout=5)
                    failure = failure or RuntimeError('Video pipe did not drain in time')
                failure = failure or writer.error
                try:
                    process.wait(timeout=30)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()
                    failure = failure or RuntimeError('Video encoder did not finish in time')
            if writer.dropped:
                warnings.append(f'Encoder backlog exceeded the memory limit. Lost {writer.dropped} images.')
            if not writer.written:
                raise RuntimeError(f'No video frames were encoded. See {log_path}') from failure
            if failure or process.returncode:
                warnings.append(f'Recording interrupted: {failure or "video encoder error"}. Preserved the playable part.')
            if audio:
                try:
                    audio.finish()
                except RuntimeError as error:
                    warnings.append(str(error))
                if audio.is_alive():
                    raise RuntimeError(f'Audio device did not release its file; captured parts preserved: {work}')
            duration = writer.written / fps
            timing = dict(seconds=round(elapsed, 3), inputFrames=frames, emptyPolls=missed,
                          outputFrames=writer.written, repeatedFrames=writer.written - writer.unique,
                          queuePeak=writer.peak, queueDrops=writer.dropped, inputFormat=layout,
                          maxPipeMs=round(writer.max_write * 1000, 2), maxFrameGapMs=round(max_gap * 1000, 2))
            if metrics is not None:
                metrics.update(timing)
            log.write(('Capture: ' + json.dumps(timing) + '\n').encode())
            log.flush()
            command = [ffmpeg, '-nostdin', '-hide_banner', '-loglevel', 'warning', '-n',
                       '-filter_threads', '1', '-threads', '2', '-i', str(video)]
            have_audio = False
            if audio and audio.path.exists():
                try:
                    with wave.open(str(audio.path), 'rb') as wav:
                        have_audio = wav.getnframes() > 0
                except (wave.Error, EOFError, OSError) as error:
                    warnings.append(f'Cannot read captured audio: {error}')
            if have_audio:
                command += ['-ss', str(max(0, audio_start - audio.started)), '-i', str(audio.path),
                            '-map', '0:v:0', '-map', '1:a:0', '-c:a', 'aac', '-b:a', '192k',
                            # An explicit end avoids unbounded apad/shortest muxing.
                            '-af', 'apad']
            else:
                command += ['-map', '0:v:0', '-an']
                if audio:
                    warnings.append('Audio device supplied no samples; saved video without audio.')
            # Video is already CFR. Copy packets while synchronizing audio.
            command += ['-c:v', 'copy', '-t', str(duration),
                        '-video_track_timescale', str(fps), '-movflags', '+faststart', str(completed)]
            print('Saving gameplay MP4... Keep this window open until Saved: appears.', flush=True)
            try:
                result = subprocess.run(command, stderr=log, timeout=max(120, duration * 4),
                                        creationflags=subprocess.CREATE_NO_WINDOW | subprocess.CREATE_NEW_PROCESS_GROUP |
                                        subprocess.BELOW_NORMAL_PRIORITY_CLASS)
            except subprocess.TimeoutExpired as error:
                raise RuntimeError(f'MP4 finalization timed out; captured parts preserved: {work}. See {log_path}') from error
            if result.returncode:
                raise RuntimeError(f'Cannot finish gameplay MP4. See {log_path}; captured parts preserved: {work}')
            # Windows rename is atomic and refuses an existing destination.
            os.rename(completed, output)
            published = True
        finally:
            if audio:
                audio.stop_event.set()
                audio.join(timeout=5)
            if process and process.poll() is None:
                process.terminate()
                process.wait(timeout=10)
            # Remove only our known temporary files, after success or if nothing
            # was ever captured. Never remove recoverable data after an error.
            if published or not frames:
                for part in (video, completed, work / 'audio.wav'):
                    if part.exists() and not (audio and audio.is_alive()):
                        part.unlink()
                if not any(work.iterdir()):
                    work.rmdir()
    for warning in warnings:
        print(f'Warning: {warning}', flush=True)
    print(f'Saved: {output}', flush=True)
    return frames, warnings


def kernel_api():
    kernel = C.WinDLL('kernel32', use_last_error=True)
    for name, args, result in (
        ('OpenFileMappingW', [C.c_uint32, C.c_int, C.c_wchar_p], C.c_void_p),
        ('GetTickCount', [], C.c_uint32),
        ('MapViewOfFile', [C.c_void_p, C.c_uint32, C.c_uint32, C.c_uint32, C.c_size_t], C.c_void_p),
        ('UnmapViewOfFile', [C.c_void_p], C.c_int),
        ('CloseHandle', [C.c_void_p], C.c_int),
        ('OpenProcess', [C.c_uint32, C.c_int, C.c_uint32], C.c_void_p),
        ('WaitForSingleObject', [C.c_void_p, C.c_uint32], C.c_uint32),
        ('CreateMutexW', [C.c_void_p, C.c_int, C.c_wchar_p], C.c_void_p),
        ('CreateEventW', [C.c_void_p, C.c_int, C.c_int, C.c_wchar_p], C.c_void_p),
        ('OpenEventW', [C.c_uint32, C.c_int, C.c_wchar_p], C.c_void_p),
        ('SetEvent', [C.c_void_p], C.c_int),
        ('QueryFullProcessImageNameW', [C.c_void_p, C.c_uint32, C.c_wchar_p, C.POINTER(C.c_uint32)], C.c_int),
    ):
        function = getattr(kernel, name)
        function.argtypes, function.restype = args, result
    return kernel


def live_games(kernel):
    """Find v15 game publishers in this logon session, even with logging off."""
    enum = kernel.K32EnumProcesses
    enum.argtypes = [C.POINTER(C.c_uint32), C.c_uint32, C.POINTER(C.c_uint32)]
    enum.restype = C.c_int
    op = kernel.OpenFileMappingW
    count = 1024
    written = C.c_uint32()
    while True:
        ids = (C.c_uint32 * count)()
        if not enum(ids, C.sizeof(ids), C.byref(written)):
            raise C.WinError(C.get_last_error())
        if written.value < C.sizeof(ids):
            break
        count *= 2
    result = []
    for pid in ids[:written.value // 4]:
        if not pid:
            continue
        handle = op(4, False, f'Local\\KaneLynch2VR-{pid}')
        if not handle:
            continue
        try:
            address = kernel.MapViewOfFile(handle, 4, 0, 0, 16)
            if address:
                try:
                    if struct.unpack('<4I', C.string_at(address, 16)) == (0x4B4C5652, 15, 512, pid):
                        result.append(pid)
                finally:
                    kernel.UnmapViewOfFile(address)
        finally:
            kernel.CloseHandle(handle)
    return result


def choose_game(ids, preferred=0):
    if preferred in ids:
        return preferred
    if len(ids) == 1:
        return ids[0]
    if len(ids) > 1:
        raise RuntimeError('More than one VR game is running. Close the extra session or use --game-pid.')
    raise RuntimeError('Start Kane & Lynch 2 with the VR mod, then press Ctrl+F10 again.')


def verify_family_game(path, raw_sha256, package):
    """Use only this recorder's checked package to inspect an unknown raw SHA."""
    own_package = Path(__file__).resolve().parents[1]
    if package is None or Path(package).resolve() != own_package:
        raise RuntimeError('Restart the recorder from the selected mod package to verify this Steam executable.')
    ready = own_package/'package-ready.json'
    try:
        if ready.stat().st_size > 262144:
            raise ValueError('oversized package receipt')
        manifest = json.loads(ready.read_text(encoding='utf-8-sig'))
        if not isinstance(manifest, dict) or manifest.get('schema') != 1 or manifest.get('graphicsChecked') is not True:
            raise ValueError('package checks incomplete')
        files = manifest.get('files')
        if not isinstance(files, dict):
            raise ValueError('missing package identities')
        for name in ('LaunchVR.exe', 'KaneLynch2VR.dll', 'KaneLynch2VRHost.exe'):
            expected = files.get(name)
            if not isinstance(expected, str) or not re.fullmatch('[0-9a-f]{64}', expected):
                raise ValueError('missing package identity')
            if hashlib.sha256((own_package/name).read_bytes()).hexdigest() != expected:
                raise ValueError('package file changed: '+name)
    except (OSError, ValueError, TypeError) as error:
        raise RuntimeError('Cannot verify this Steam executable: the recorder package is incomplete or changed. Rebuild or reinstall it.') from error
    try:
        result = subprocess.run([str(own_package/'LaunchVR.exe'), '--verify-exe', str(path)],
            cwd=own_package, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
            timeout=10, creationflags=subprocess.CREATE_NO_WINDOW, check=False)
    except (OSError, subprocess.TimeoutExpired) as error:
        raise RuntimeError('The package executable check failed or timed out; recording was not started.') from error
    lines = result.stdout.splitlines()
    reported = re.findall(r'^SHA256: ([0-9a-f]{64})$', result.stdout, re.MULTILINE)
    if result.returncode or not lines or lines[0] != 'Steam 28000 / build 3684' or reported != [raw_sha256]:
        raise RuntimeError('The package did not recognize this Steam executable with its current raw SHA256.')


class GameProcess:
    """Retain the actual process, so a reused PID cannot extend a recording."""
    def __init__(self, kernel, pid, package=None):
        self.kernel, self.pid = kernel, pid
        self.handle = kernel.OpenProcess(0x101000, False, pid)
        if not self.handle:
            raise C.WinError(C.get_last_error())
        try:
            if not self.alive():
                raise RuntimeError('The game has already exited. Start the game before Ctrl+F10.')
            name, count = C.create_unicode_buffer(32768), C.c_uint32(32768)
            if not kernel.QueryFullProcessImageNameW(self.handle, 0, name, C.byref(count)):
                if not self.alive():
                    raise RuntimeError('The game has already exited. Start the game before Ctrl+F10.')
                raise C.WinError(C.get_last_error())
            self.path = Path(name.value)
            supported = {
                'e34046a4c5605b89a40daddf4c65928335a08f90e000ebad25ecf56d83d8d285',
                '510a34debca12e543b5c08d198249a124ebed835ed9038915d4c27dd10c04fc9',
                '5b0a58666003c560e2f1bfdb20ac3a3e9eebab4887d57e0791367cfa9cf50365',
            }
            if self.path.name.lower() != 'kl2.exe':
                raise RuntimeError('The process is not a supported Steam/GOG Kane & Lynch 2 executable.')
            self.sha256 = hashlib.sha256(self.path.read_bytes()).hexdigest()
            if self.sha256 not in supported:
                verify_family_game(self.path, self.sha256, package)
                if hashlib.sha256(self.path.read_bytes()).hexdigest() != self.sha256:
                    raise RuntimeError('The game executable changed during verification; recording was not started.')
            if not self.alive():
                raise RuntimeError('The game has already exited.')
        except BaseException:
            self.close()
            raise

    def alive(self):
        result = self.kernel.WaitForSingleObject(self.handle, 0)
        if result == 0xffffffff:
            raise C.WinError(C.get_last_error())
        return result == 0x102

    def close(self):
        if self.handle:
            self.kernel.CloseHandle(self.handle)
            self.handle = None


class GlobalHotkeys:
    """Register real global hotkeys; no game hook, polling or focus changes."""
    ACTIONS = {1: 'start', 2: 'stop', 3: 'quit'}

    def __init__(self):
        self.events = queue.Queue()
        self.ready = threading.Event()
        self.error, self.thread_id = None, 0
        self.thread = threading.Thread(target=self.run, daemon=True)
        self.thread.start()
        if not self.ready.wait(5):
            raise RuntimeError('Hotkey registration timed out.')
        if self.error:
            raise RuntimeError(self.error)

    def run(self):
        from ctypes import wintypes
        user = C.WinDLL('user32', use_last_error=True)
        user.RegisterHotKey.argtypes = [C.c_void_p, C.c_int, C.c_uint, C.c_uint]
        user.UnregisterHotKey.argtypes = [C.c_void_p, C.c_int]
        user.PeekMessageW.argtypes = [C.POINTER(wintypes.MSG), C.c_void_p, C.c_uint, C.c_uint, C.c_uint]
        user.GetAsyncKeyState.argtypes = [C.c_int]
        user.GetAsyncKeyState.restype = C.c_short
        registered = []
        try:
            self.thread_id = C.windll.kernel32.GetCurrentThreadId()
            for number, key in ((1, 0x79), (2, 0x7a), (3, 0x7b)):
                if not user.RegisterHotKey(None, number, 0x4002, key):  # CTRL | NOREPEAT
                    raise RuntimeError(f'Ctrl+F{number+9} is already in use; close the other recorder/application.')
                registered.append(number)
            self.ready.set()
            message = wintypes.MSG()
            held = {number: False for number in self.ACTIONS}
            last_event = (0, 0.0)

            def emit(number):
                nonlocal last_event
                now = time.monotonic()
                if last_event[0] != number or now-last_event[1] >= .15:
                    self.events.put(self.ACTIONS[number])
                    last_event = (number, now)

            while True:
                while user.PeekMessageW(C.byref(message), None, 0, 0, 1):
                    if message.message == 0x12:  # WM_QUIT, our own thread.
                        return
                    if message.message == 0x312 and message.wParam in self.ACTIONS:
                        emit(message.wParam)
                # Some exclusive fullscreen/input paths swallow WM_HOTKEY.
                # Observe the same chords as a fallback; no game hook, input
                # injection or focus change. Rising edges avoid held repeats.
                ctrl = bool(user.GetAsyncKeyState(0x11) & 0x8000)
                for number, key in ((1, 0x79), (2, 0x7a), (3, 0x7b)):
                    down = ctrl and bool(user.GetAsyncKeyState(key) & 0x8000)
                    if down and not held[number]:
                        emit(number)
                    held[number] = down
                time.sleep(.01)
        except Exception as error:
            self.error = str(error)
            self.events.put('quit')
        finally:
            for number in registered:
                user.UnregisterHotKey(None, number)
            self.ready.set()

    def close(self):
        user = C.WinDLL('user32', use_last_error=True)
        user.PostThreadMessageW.argtypes = [C.c_uint32, C.c_uint, C.c_size_t, C.c_ssize_t]
        if self.thread.is_alive():
            user.PostThreadMessageW(self.thread_id, 0x12, 0, 0)  # WM_QUIT, our own thread only
            self.thread.join(3)


def sound(kind, device=''):
    tones = {'requested': (650,), 'start': (900, 1200), 'stop': (1200, 900),
             'saved': (800, 1100), 'cancelled': (550, 550), 'error': (350, 350, 350)}[kind]
    if device:
        try:
            # Use the same output as the game's launcher, including Meta
            # headphones when only the game is routed there. System Beep alone
            # can be inaudible in the headset on a different default endpoint.
            import soundcard as sc
            import numpy as np
            ole = C.WinDLL('ole32')
            result = ole.CoInitializeEx(None, 0)
            try:
                speaker = sc.get_speaker(device)
                segments = []
                for frequency in tones:
                    t = np.arange(4800) / 48000
                    envelope = np.minimum(1, np.minimum(t/.008, (.1-t)/.008))
                    segments.extend((.18*np.sin(2*np.pi*frequency*t)*envelope, np.zeros(1440)))
                samples = np.concatenate(segments)
                speaker.play(np.column_stack((samples, samples)), samplerate=48000)
                return
            finally:
                if result in (0, 1):
                    ole.CoUninitialize()
        except Exception as error:
            print('Recorder signal device fallback: '+str(error), flush=True)
    import winsound
    try:
        for frequency in tones:
            winsound.Beep(frequency, 110)
    except RuntimeError:
        pass


class Recorder:
    def __init__(self, args, kernel):
        self.args, self.kernel = args, kernel
        self.stop_event = threading.Event()
        self.thread = None
        self.encoder = None
        self.failed = False
        self.signal_device = args.audio_device

    def state(self, phase, **details):
        value = dict(phase=phase, controllerPid=os.getpid(), updated=time.time(), **details)
        path = self.args.package / 'KaneLynch2VR-recorder-status.json'
        stage = path.with_suffix('.tmp')
        stage.write_text(json.dumps(value, ensure_ascii=False, indent=2), encoding='utf-8')
        os.replace(stage, path)
        print(phase + ': ' + json.dumps(details, ensure_ascii=False), flush=True)

    def start(self):
        if self.thread and self.thread.is_alive():
            return  # Repeated start never splits or overwrites a clip.
        self.stop_event.clear()
        print('Ctrl+F10 received: recording requested.', flush=True)
        self.thread = threading.Thread(target=self.capture, daemon=False)
        self.thread.start()

    def stop(self):
        if self.thread and self.thread.is_alive() and not self.stop_event.is_set():
            print('Stop received: finishing the current recording.', flush=True)
            sound('stop', self.signal_device)
        self.stop_event.set()

    def capture(self):
        game = compositor = None
        self.failed = False
        try:
            launched_pid = getattr(self.args, 'game_pid', 0)
            if getattr(self.args, 'hotkeys', False) and not getattr(self.args, 'manual', False):
                path = active_package_path(self.args.package)
                if path.is_file() and path.stat().st_size <= 16384:
                    selected = json.loads(path.read_text('utf-8'))
                    package = Path(selected['package'])
                    if (package/'KaneLynch2VRHost.exe').is_file() and (package/'KaneLynch2VR.dll').is_file():
                        self.args.package = package
                        self.args.output_directory = Path(selected['output'])
                        launched_pid = selected.get('gamePid', 0)
            self.state('starting')
            pid = launched_pid or choose_game(live_games(self.kernel))
            if not isinstance(pid, int) or pid <= 0:
                raise RuntimeError('No game PID in this package. Start the game using this package first.')
            game = GameProcess(self.kernel, pid, self.args.package)
            self.signal_device = launcher_audio_device(pid, self.args.audio_device, self.args.package, self.kernel)
            sound('requested', self.signal_device)
            if not self.encoder:
                ffmpeg = find_ffmpeg(self.args.encoder == 'software')
                if not ffmpeg:
                    raise RuntimeError('FFmpeg is not installed or not on PATH.')
                encoder = select_encoder(ffmpeg, self.args.encoder)
                if encoder == 'software':
                    ffmpeg = find_ffmpeg(True)
                    if not ffmpeg:
                        raise RuntimeError('Software recording needs FFmpeg with libx264 on PATH.')
                self.encoder = ffmpeg, encoder
            if self.stop_event.is_set():
                self.state('ready', cancelled=True)
                sound('cancelled', self.signal_device)
                return
            ffmpeg, encoder = self.encoder
            compositor = CompositorFrames(self.kernel, pid, 0 if self.args.eye == 'left' else 1, self.args.fps)
            frame = None
            self.state('waiting_for_frames', gamePid=pid)
            # Startup/loading/F9 replacement may take arbitrarily long. Only
            # explicit stop or the retained game process ending cancels this.
            deadline = time.monotonic() + 20
            while frame is None and game.alive() and not self.stop_event.is_set():
                responding, frame = compositor.read()
                if responding:
                    deadline = time.monotonic() + 20
                if time.monotonic() >= deadline:
                    raise RuntimeError('No recording response from the VR host. Use the current VR package and keep the headset active.')
                self.stop_event.wait(.03)
            if frame is None:
                self.state('ready', cancelled=True)
                sound('cancelled', self.signal_device)
                return
            audio_device = '' if self.args.no_audio else launcher_audio_device(
                pid, self.args.audio_device, self.args.package, self.kernel)
            output = self.args.output_directory / (datetime.now().strftime('KaneLynch2-%Y%m%d-%H%M%S-%f') + '.mp4')

            def began():
                self.state('recording', gamePid=pid, output=str(output), encoder=encoder)
                sound('start', self.signal_device)

            def finished():
                compositor.stop()
                self.state('saving', gamePid=pid, output=str(output))

            timing = {}
            count, warnings = record_clip(ffmpeg, output, frame, self.args.fps, self.args.seconds,
                lambda: compositor.read()[1], lambda: self.stop_event.is_set() or not game.alive(),
                audio_device=audio_device, no_audio=self.args.no_audio, encoder=encoder,
                capture_finished=finished, recording_started=began, metrics=timing)
            self.state('ready', lastOutput=str(output), frames=count, warnings=warnings, timing=timing)
            sound('saved', self.signal_device)
        except Exception as error:
            self.failed = True
            self.state('error', message=str(error))
            traceback.print_exc()
            sound('error', self.signal_device)
        finally:
            if compositor:
                compositor.close()
            if game:
                game.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--package', type=Path, default=Path(__file__).resolve().parents[1])
    parser.add_argument('--game-pid', type=int, default=0, help='Qualified game PID supplied by LaunchVR')
    parser.add_argument('--output-directory', type=Path)
    parser.add_argument('--manual', action='store_true', help='Discover the running game on each start')
    parser.add_argument('--hotkeys', action='store_true', help='Arm Ctrl+F10 start / Ctrl+F11 stop / Ctrl+F12 exit')
    parser.add_argument('--quit', action='store_true', help='Save and stop the existing recorder controller')
    parser.add_argument('--background', action='store_true', help='Write controller output to logs/recorder-controller.log')
    parser.add_argument('--eye', choices=('left', 'right'), default='left')
    parser.add_argument('--fps', type=int, choices=range(1, 61), default=60)
    parser.add_argument('--seconds', type=float, default=0)
    parser.add_argument('--audio-device', default='')
    parser.add_argument('--no-audio', action='store_true')
    parser.add_argument('--list-audio-devices', action='store_true')
    parser.add_argument('--encoder', choices=('auto', 'nvenc', 'software'), default='auto')
    args = parser.parse_args()
    if os.name != 'nt':
        parser.error('Windows is required.')
    if not math.isfinite(args.seconds) or args.seconds < 0:
        parser.error('--seconds must be zero or positive.')
    if not 0 <= args.game_pid <= 0xffffffff:
        parser.error('--game-pid must be a Windows process ID.')
    args.package = args.package.resolve()
    args.output_directory = (args.output_directory or args.package / 'recordings').resolve()
    if args.background:
        log_folder = args.package / 'logs'
        log_folder.mkdir(parents=True, exist_ok=True)
        sys.stdout = sys.stderr = (log_folder / 'recorder-controller.log').open('a', encoding='utf-8', buffering=1)
    if args.list_audio_devices:
        import soundcard as sc
        for device in sc.all_speakers():
            print(device.name)
        return 0
    kernel = kernel_api()
    quit_name = 'Local\\KaneLynch2VR-Recorder-Quit'
    if args.quit:
        event = kernel.OpenEventW(2, False, quit_name)
        if event:
            try:
                if not kernel.SetEvent(event):
                    raise C.WinError(C.get_last_error())
            finally:
                kernel.CloseHandle(event)
        return 0
    if not args.no_audio:
        # Keep SoundCard's module-wide COM initialization on the main thread
        # across repeated recordings; capture threads initialize their own COM.
        import soundcard
        import numpy
    if args.hotkeys:
        publish_active_package(args)
    # Hotkeys are session-global, even if several package launchers are opened.
    mutex = kernel.CreateMutexW(None, False, 'Local\\KaneLynch2VR-Recorder')
    if not mutex:
        raise C.WinError(C.get_last_error())
    if C.get_last_error() == 183:
        kernel.CloseHandle(mutex)
        print('Kane & Lynch 2 recorder is already armed.', flush=True)
        return 0
    quit_event = kernel.CreateEventW(None, True, False, quit_name)
    if not quit_event:
        kernel.CloseHandle(mutex)
        raise C.WinError(C.get_last_error())
    recorder, hotkeys = Recorder(args, kernel), None
    try:
        if args.hotkeys:
            hotkeys = GlobalHotkeys()
            recorder.state('ready', hotkeys='Ctrl+F10 start; Ctrl+F11 stop/save; Ctrl+F12 exit')
            print('No video/audio is captured until Ctrl+F10. Each start creates a new MP4.', flush=True)
            while True:
                if kernel.WaitForSingleObject(quit_event, 0) == 0:
                    action = 'quit'
                else:
                    try:
                        action = hotkeys.events.get(timeout=.25)
                    except queue.Empty:
                        continue
                if action == 'start':
                    recorder.start()
                else:
                    recorder.stop()
                    if action == 'quit':
                        break
        else:
            recorder.start()
            recorder.thread.join()
    except KeyboardInterrupt:
        recorder.stop()
    finally:
        recorder.stop()
        if recorder.thread:
            recorder.thread.join()  # Wait for the owned encoder to finish MP4.
        if hotkeys:
            hotkeys.close()
        recorder.state('stopped')
        kernel.CloseHandle(quit_event)
        kernel.CloseHandle(mutex)
    return 1 if recorder.failed else 0


if __name__ == '__main__':
    try:
        raise SystemExit(main())
    except (OSError, RuntimeError, ImportError) as error:
        print(f'Recording failed: {error}', file=sys.stderr, flush=True)
        raise SystemExit(1)
