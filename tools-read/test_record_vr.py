"""Real Windows hotkey/message-loop, recorder IPC and playable A/V regression tests."""
import atexit
import uuid
import ctypes as C
import importlib.util
import json
from pathlib import Path
import queue
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from unittest.mock import Mock, patch
from types import SimpleNamespace

# Exercise the real recorder on private source pages with distinct OS object
# names and hotkey chords. A user's already armed controller must neither block
# these tests nor receive the test child's quit event. No recorder logic changes.
_recorder_fixture = tempfile.TemporaryDirectory(prefix='kl2-recorder-tests-')
atexit.register(_recorder_fixture.cleanup)
_recorder_source = Path(__file__).with_name('record-vr.py').read_text(encoding='utf-8')
_chords = '((1, 0x79), (2, 0x7a), (3, 0x7b))'
assert _recorder_source.count(_chords) == 2
assert _recorder_source.count('KaneLynch2VR-Recorder') == 2
_recorder_source = _recorder_source.replace('KaneLynch2VR-Recorder', 'KaneLynch2VR-Recorder-Test-' + uuid.uuid4().hex)
_recorder_source = _recorder_source.replace(_chords, '((1, 0x85), (2, 0x86), (3, 0x87))').replace('0x4002, key', '0x4006, key')
game_tag = 'Local\\KL2Test-' + uuid.uuid4().hex + '-'
_recorder_source = _recorder_source.replace(r'Local\\KaneLynch2VR-{pid}', game_tag.replace('\\', '\\\\') + '{pid}')
_recorder_path = Path(_recorder_fixture.name) / 'record-vr.py'
_recorder_path.write_text(_recorder_source, encoding='utf-8')
spec = importlib.util.spec_from_file_location('record_vr', _recorder_path)
r = importlib.util.module_from_spec(spec)
spec.loader.exec_module(r)


class FamilyExecutableQualification(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.package = Path(self.directory.name)
        self.script = self.package/'tools-read/record-vr.py'
        self.game = self.package/'game/kl2.exe'
        self.raw = 'a'*64
        files = {}
        for name in ('LaunchVR.exe', 'KaneLynch2VR.dll', 'KaneLynch2VRHost.exe'):
            data = ('checked fixture '+name).encode()
            (self.package/name).write_bytes(data)
            files[name] = r.hashlib.sha256(data).hexdigest()
        (self.package/'package-ready.json').write_text(json.dumps(
            dict(schema=1, graphicsChecked=True, files=files)))
        self.report = SimpleNamespace(returncode=0,
            stdout='Steam 28000 / build 3684\nSHA256: '+self.raw+'\nNo game launched or patched.\n')

    def test_unknown_raw_sha_uses_only_same_checked_package_read_only(self):
        with patch.object(r, '__file__', str(self.script)), patch.object(r.subprocess, 'run', return_value=self.report) as run:
            r.verify_family_game(self.game, self.raw, self.package)
        args, options = run.call_args
        self.assertEqual(args[0], [str(self.package/'LaunchVR.exe'), '--verify-exe', str(self.game)])
        self.assertEqual(options['cwd'], self.package)
        self.assertEqual(options['timeout'], 10)
        self.assertEqual(options['creationflags'], subprocess.CREATE_NO_WINDOW)

    def test_cross_package_and_tampered_launcher_are_rejected_before_execution(self):
        with patch.object(r, '__file__', str(self.script)), patch.object(r.subprocess, 'run') as run:
            with self.assertRaisesRegex(RuntimeError, 'Restart the recorder'):
                r.verify_family_game(self.game, self.raw, self.package/'another package')
            (self.package/'LaunchVR.exe').write_bytes(b'changed launcher')
            with self.assertRaisesRegex(RuntimeError, 'incomplete or changed'):
                r.verify_family_game(self.game, self.raw, self.package)
            run.assert_not_called()

    def test_game_process_preserves_raw_owner_and_rejects_a_changed_file(self):
        self.game.parent.mkdir()
        self.game.write_bytes(b'unknown signed profile fixture')
        def image_name(_handle, _flags, name, _count):
            name.value = str(self.game)
            return 1
        kernel = SimpleNamespace(OpenProcess=Mock(return_value=1), WaitForSingleObject=Mock(return_value=258),
            CloseHandle=Mock(), QueryFullProcessImageNameW=Mock(side_effect=image_name))
        expected = r.hashlib.sha256(self.game.read_bytes()).hexdigest()
        with patch.object(r, 'verify_family_game') as verify:
            game = r.GameProcess(kernel, 123, self.package)
            try:
                verify.assert_called_once_with(self.game, expected, self.package)
                self.assertEqual(game.sha256, expected)
            finally:
                game.close()
        kernel.CloseHandle.reset_mock()
        with patch.object(r, 'verify_family_game', side_effect=lambda *_: self.game.write_bytes(b'changed')):
            with self.assertRaisesRegex(RuntimeError, 'changed during verification'):
                r.GameProcess(kernel, 123, self.package)
        kernel.CloseHandle.assert_called_once_with(1)

    def test_timeout_and_false_raw_identity_do_not_authorize_recording(self):
        with patch.object(r, '__file__', str(self.script)), patch.object(r.subprocess, 'run') as run:
            run.side_effect = subprocess.TimeoutExpired('fixture', 10)
            with self.assertRaisesRegex(RuntimeError, 'timed out'):
                r.verify_family_game(self.game, self.raw, self.package)
            run.side_effect = None
            run.return_value = SimpleNamespace(returncode=0, stdout=self.report.stdout.replace(self.raw, 'b'*64))
            with self.assertRaisesRegex(RuntimeError, 'current raw SHA256'):
                r.verify_family_game(self.game, self.raw, self.package)
            run.return_value = SimpleNamespace(returncode=2, stdout=self.report.stdout)
            with self.assertRaisesRegex(RuntimeError, 'did not recognize'):
                r.verify_family_game(self.game, self.raw, self.package)


class WireAndHotkeys(unittest.TestCase):


    def test_live_playback_works_without_logs_and_ignores_stale_routes(self):
        import mmap
        import os
        kernel, pid = r.kernel_api(), os.getpid()
        with tempfile.TemporaryDirectory() as folder, mmap.mmap(-1, 512, tagname=f'Local\\KaneLynch2VR-Playback-{pid}') as wire:
            def read():
                return r.launcher_audio_device(pid, '', folder, kernel, 0)
            struct.pack_into('<6I', wire, 0, 0x32414C50, 1, 512, pid, 2, kernel.GetTickCount())
            wire[24:32] = b'Headset\0'
            self.assertEqual(read(), 'Headset')
            self.assertEqual(r.launcher_audio_device(pid, 'Explicit', folder, kernel), 'Explicit')
            struct.pack_into('<I', wire, 16, 3)
            self.assertEqual(read(), '')
            struct.pack_into('<II', wire, 16, 4, (kernel.GetTickCount() - 5000) & 0xffffffff)
            self.assertEqual(read(), '')
            struct.pack_into('<III', wire, 12, pid + 1, 6, kernel.GetTickCount())
            self.assertEqual(read(), '')

    def test_manual_discovery_qualifies_header_and_refuses_ambiguous_sessions(self):
        import mmap
        import os
        kernel, pid = r.kernel_api(), os.getpid()
        with mmap.mmap(-1, 512, tagname=game_tag + str(pid)) as game:
            game[:16] = struct.pack('<4I', 0x4B4C5652, 14, 512, pid)
            self.assertEqual(r.live_games(kernel), [])
            game[:16] = struct.pack('<4I', 0x4B4C5652, 15, 512, pid + 1)
            self.assertEqual(r.live_games(kernel), [])
            game[:16] = struct.pack('<4I', 0x4B4C5652, 15, 512, pid)
            self.assertEqual(r.choose_game(r.live_games(kernel)), pid)
            with self.assertRaisesRegex(RuntimeError, 'More than one'):
                r.choose_game([pid, pid + 1])
        with self.assertRaisesRegex(RuntimeError, 'Ctrl\\+F10'):
            r.choose_game(r.live_games(kernel))

    @unittest.skipUnless(shutil.which('ffmpeg'), 'FFmpeg needed')
    def test_manual_start_saves_60fps_clip_with_no_game_status_file(self):
        import mmap
        import os
        kernel, pid = r.kernel_api(), os.getpid()
        with tempfile.TemporaryDirectory() as folder, mmap.mmap(-1, 512, tagname=game_tag + str(pid)) as game:
            game[:16] = struct.pack('<4I', 0x4B4C5652, 15, 512, pid)
            args = SimpleNamespace(package=Path(folder), output_directory=Path(folder)/'recordings',
                audio_device='', encoder='software', eye='left', no_audio=True, manual=True,
                fps=60, hotkeys=True, seconds=.45, game_pid=0)
            r.active_package_path(args.package).write_text('invalid stale data')
            controller = r.Recorder(args, kernel)
            with patch.object(r, 'GameProcess') as verify, patch.object(r, 'sound'):
                controller.start()
                try:
                    deadline = time.monotonic() + 10
                    while controller.thread.is_alive() and time.monotonic() < deadline:
                        path = Path(folder)/'KaneLynch2VR-recorder-status.json'
                        if path.exists() and json.loads(path.read_text())['phase'] == 'waiting_for_frames':
                            break
                        time.sleep(.025)
                    else:
                        self.fail('No compositor request')
                    with mmap.mmap(-1, r.RECORDING_MAP_SIZE, tagname=f'Local\\KaneLynch2VR-Recording-{pid}') as wire:
                        self.assertEqual(struct.unpack_from('<4I', wire, 28), (0, 60, 1920, 1080))
                        struct.pack_into('<I2Ii4IQ', wire, 64, 1, pid, kernel.GetTickCount(),
                                         0, 1, 1920, 1080, 7680, 1)
                        wire[128:128+1920*1080*4] = bytes((15, 30, 230, 255)) * (1920 * 1080)
                        struct.pack_into('<I', wire, 64, 2)
                        controller.thread.join(15)
                        self.assertFalse(controller.thread.is_alive())
                        self.assertEqual(struct.unpack_from('<I', wire, 20)[0], 0)
                finally:
                    controller.stop()
                    controller.thread.join(5)
                verify.assert_called_once_with(kernel, pid, args.package)
            self.assertFalse(controller.failed)
            self.assertFalse((args.package/'KaneLynch2VR-status.json').exists())
            output = json.loads(path.read_text())['lastOutput']
            decoded = subprocess.run(['ffmpeg', '-hide_banner', '-i', output, '-vf', 'scale=1:1',
                '-pix_fmt', 'rgb24', '-f', 'rawvideo', 'pipe:1'], capture_output=True)
            self.assertEqual(decoded.returncode, 0, decoded.stderr)
            self.assertRegex(decoded.stderr, rb'Video: h264[^\r\n]+1920x1080[^\r\n]+ 60 fps')
            self.assertGreater(len(decoded.stdout), 3)
            self.assertGreater(decoded.stdout[0], decoded.stdout[2] + 100)

    def test_exited_game_reports_actionable_error_before_querying_image(self):
        kernel = SimpleNamespace(OpenProcess=Mock(return_value=1), WaitForSingleObject=Mock(return_value=0),
            CloseHandle=Mock(), QueryFullProcessImageNameW=Mock())
        with self.assertRaisesRegex(RuntimeError, 'already exited'):
            r.GameProcess(kernel, 123)
        kernel.QueryFullProcessImageNameW.assert_not_called()
        kernel.CloseHandle.assert_called_once_with(1)
    def test_fullscreen_fallback_receives_edges_without_wm_hotkey(self):
        stopped = threading.Event()
        step = 0
        def peek(message, *_):
            if stopped.is_set():
                message._obj.message = 0x12
                return 1
            return 0  # Deliberately no WM_HOTKEY delivery.
        def key(number):
            nonlocal step
            if number == 0x11:
                step += 1
                return 0x8000
            return 0x8000 if (number == 0x85 and step <= 5) or (number == 0x86 and 10 <= step <= 15) else 0
        user = SimpleNamespace(RegisterHotKey=Mock(return_value=1), UnregisterHotKey=Mock(),
            PeekMessageW=Mock(side_effect=peek), GetAsyncKeyState=Mock(side_effect=key),
            PostThreadMessageW=Mock(side_effect=lambda *_: stopped.set() or 1))
        with patch.object(r.C, 'WinDLL', return_value=user):
            hotkeys = r.GlobalHotkeys()
            try:
                self.assertEqual(hotkeys.events.get(timeout=2), 'start')
                with self.assertRaises(queue.Empty):
                    hotkeys.events.get(timeout=.025)
                self.assertEqual(hotkeys.events.get(timeout=2), 'stop')
            finally:
                hotkeys.close()
        self.assertFalse(hotkeys.thread.is_alive())

    def test_recorder_signals_request_start_saved_and_cancel_distinctly(self):
        with tempfile.TemporaryDirectory() as directory:
            package = Path(directory)
            # A release with all diagnostics disabled has no game status file.
            live = patch.object(r, 'live_games', return_value=[123])
            live.start()
            self.addCleanup(live.stop)
            args = SimpleNamespace(package=package, output_directory=package, audio_device='Meta output',
                eye='left', fps=60, seconds=0, no_audio=True, encoder='software')
            frame = r.Frame(2, 2, bytes(16), (), 1)
            source = Mock()
            source.read.return_value = (True, frame)
            def clip(*_, **kw):
                kw['recording_started']()
                kw['capture_finished']()
                return 12, []
            with patch.object(r, 'GameProcess'), patch.object(r, 'CompositorFrames', return_value=source), \
                 patch.object(r, 'launcher_audio_device', return_value='Meta output'), \
                 patch.object(r, 'record_clip', side_effect=clip), patch.object(r, 'sound') as cue:
                recorder = r.Recorder(args, None)
                recorder.encoder = ('fixture-ffmpeg', 'software')
                recorder.capture()
                self.assertEqual([x.args for x in cue.call_args_list],
                    [('requested', 'Meta output'), ('start', 'Meta output'), ('saved', 'Meta output')])
                cue.reset_mock()
                recorder.stop_event.set()
                recorder.capture()
                self.assertEqual([x.args[0] for x in cue.call_args_list], ['requested', 'cancelled'])

    def test_background_controller_stays_idle_singleton_and_shuts_down_cleanly(self):
        with tempfile.TemporaryDirectory() as directory:
            package = Path(directory)
            command = [sys.executable, str(Path(r.__file__).resolve()), '--package', directory]
            controller = subprocess.Popen(command + ['--hotkeys', '--no-audio', '--background'],
                creationflags=subprocess.CREATE_NO_WINDOW)
            try:
                status = package / 'KaneLynch2VR-recorder-status.json'
                deadline = time.monotonic() + 6
                value = {}
                while time.monotonic() < deadline and controller.poll() is None:
                    if status.exists():
                        value = json.loads(status.read_text(encoding='utf-8'))
                        if value.get('phase') == 'ready':
                            break
                    time.sleep(.03)
                self.assertEqual(value.get('controllerPid'), controller.pid)
                self.assertEqual(value.get('phase'), 'ready')
                duplicate = subprocess.run(command + ['--hotkeys', '--no-audio', '--background'], timeout=5)
                self.assertEqual(duplicate.returncode, 0)
                self.assertFalse((package / 'recordings').exists(), 'idle must not capture images or sound')
                stop = subprocess.run(command + ['--quit'], timeout=5)
                self.assertEqual(stop.returncode, 0)
                self.assertEqual(controller.wait(timeout=5), 0)
                self.assertEqual(json.loads(status.read_text(encoding='utf-8'))['phase'], 'stopped')
            finally:
                if controller.poll() is None:
                    controller.terminate()  # Retained test child only.
                    controller.wait(timeout=5)

    def test_existing_controller_uses_newly_launched_package_and_pid(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            old, current = root/'old', root/'current'
            old.mkdir(); current.mkdir()
            for name in ['KaneLynch2VRHost.exe', 'KaneLynch2VR.dll']:
                (current/name).touch()
            # No status file yet: a successful native launch supplies its PID
            # directly, so early hotkeys cannot bind an old package's status.
            args = SimpleNamespace(package=current, output_directory=current/'recordings', game_pid=321)
            with patch.object(r, 'active_package_path', return_value=root/'active.json'):
                r.publish_active_package(args)
                args = SimpleNamespace(package=old, output_directory=old, game_pid=0, hotkeys=True,
                    audio_device='', eye='left', fps=60, seconds=0, no_audio=True, encoder='software')
                source = Mock()
                source.read.return_value = (True, r.Frame(2, 2, bytes(16), (), 1))
                with patch.object(r, 'GameProcess') as game, patch.object(r, 'CompositorFrames', return_value=source), \
                     patch.object(r, 'launcher_audio_device', return_value=''), patch.object(r, 'sound'), \
                     patch.object(r, 'record_clip', return_value=(12, [])):
                    recorder = r.Recorder(args, None)
                    recorder.encoder = ('fixture-ffmpeg', 'software')
                    recorder.capture()
                    game.assert_called_once_with(None, 321, current)
                    self.assertFalse(recorder.failed)
                    self.assertEqual(args.package, current)
                    self.assertEqual(args.output_directory, current/'recordings')
                    self.assertFalse((old/'KaneLynch2VR-recorder-status.json').exists())
                    self.assertEqual(json.loads((current/'KaneLynch2VR-recorder-status.json').read_text())['phase'], 'ready')

    def test_private_wire_holds_invalid_frames_and_recovers_after_replacement(self):
        kernel = r.kernel_api()
        source = r.CompositorFrames(kernel, 0x70000000 + __import__('os').getpid(), 0, 60)
        self.addCleanup(source.close)
        base = source.address
        self.assertEqual(struct.unpack('<4I', C.string_at(base, 16)),
                         (r.RECORDING_MAGIC, 1, r.RECORDING_MAP_SIZE, source.pid))
        self.assertEqual(C.c_uint32.from_address(base + 48).value, 0x444D4E44)
        C.c_uint32.from_address(base + 52).value = 0
        source.read()
        self.assertNotEqual(C.c_uint32.from_address(base + 52).value, 0)
        request = struct.unpack('<8I', C.string_at(base + 16, 32))
        self.assertEqual(request[3:7], (0, 60, 1920, 1080))
        pixels = bytes((15, 30, 230, 255)) * (1920 * 1080)

        def publish(kind=1, error=0, width=1920, tick=None, host=123):
            C.c_uint32.from_address(base + 64).value = 1
            C.memmove(base + 68, struct.pack('<2Ii4I', host, tick or kernel.GetTickCount(),
                error, kind, width, 1080, width * 4), 28)
            C.c_uint64.from_address(base + 96).value = 5
            C.memmove(base + 128, pixels, len(pixels))
            C.c_uint32.from_address(base + 64).value = 2

        publish()
        self.assertEqual(source.read()[1].pixels, pixels)
        self.assertIsNone(source.read()[1], 'do not copy a held 1080p frame twice')
        C.c_uint32.from_address(base + 64).value = 3
        self.assertIsNone(source.read()[1], 'host died halfway through publishing')
        publish(width=2049)
        self.assertIsNone(source.read()[1], 'invalid dimensions cannot stop the encoder or overread')
        publish(error=-92003)
        self.assertIsNone(source.read()[1], 'graphics failure keeps recording alive')
        publish(tick=(kernel.GetTickCount() - 3000) & 0xffffffff)
        self.assertIsNone(source.read()[1], 'expired host pixels must be held by the recorder')
        for kind in (2, 3, 4, 1):
            publish(kind=kind, host=456)
            frame = source.read()[1]
            self.assertEqual(frame.kind, kind, 'replacement host/menu/scope resumes on the same request')
        source.stop()
        self.assertEqual(C.c_uint32.from_address(base + 20).value, 0)

    def test_actual_registered_hotkeys_receive_messages_and_release_on_close(self):
        hotkeys = r.GlobalHotkeys()
        self.addCleanup(hotkeys.close)
        user = C.WinDLL('user32', use_last_error=True)
        user.PostThreadMessageW.argtypes = [C.c_uint32, C.c_uint, C.c_size_t, C.c_ssize_t]
        for number, expected in ((1, 'start'), (2, 'stop'), (1, 'start'), (2, 'stop'), (3, 'quit')):
            self.assertTrue(user.PostThreadMessageW(hotkeys.thread_id, 0x312, number, 0))
            self.assertEqual(hotkeys.events.get(timeout=2), expected)
        with self.assertRaisesRegex(RuntimeError, 'already in use'):
            r.GlobalHotkeys()
        hotkeys.close()
        replacement = r.GlobalHotkeys()
        replacement.close()


class FixtureAudio(threading.Thread):
    def __init__(self, path, device):
        super().__init__(daemon=True)
        self.path, self.error, self.started, self.device_name = path, None, 0, 'synthetic stereo'
        self.ready, self.stop_event = threading.Event(), threading.Event()

    def run(self):
        import wave
        self.started = time.monotonic()
        with wave.open(str(self.path), 'wb') as wav:
            wav.setparams((2, 2, 48000, 0, 'NONE', 'not compressed'))
            wav.writeframesraw(struct.pack('<hh', 1200, -1200) * 4800)
            self.ready.set()
            while not self.stop_event.wait(.1):
                wav.writeframesraw(struct.pack('<hh', 1200, -1200) * 4800)

    def finish(self):
        self.stop_event.set()
        self.join(2)


@unittest.skipUnless(shutil.which('ffmpeg'), 'FFmpeg is needed')
class ContinuousVideo(unittest.TestCase):
    def test_loading_gap_keeps_wall_time_audio_and_new_mission_in_one_mp4(self):
        initial = r.Frame(64, 36, bytes((15, 15, 220, 255)) * 64 * 36, (), 1)
        following = initial._replace(pixels=bytes((220, 15, 15, 255)) * 64 * 36)
        reads = 0

        def read():
            nonlocal reads
            reads += 1
            if reads == 1:
                time.sleep(2.3)  # A stalled source must not shorten the timeline.
            return following

        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / 'two-missions.mp4'
            count, warnings = r.record_clip(shutil.which('ffmpeg'), output, initial, 10, 3.4,
                read, lambda: False, audio_factory=FixtureAudio)
            self.assertFalse(warnings)
            decoded = subprocess.run([shutil.which('ffmpeg'), '-v', 'error', '-i', str(output),
                '-vf', 'scale=1:1', '-pix_fmt', 'rgb24', '-f', 'rawvideo', 'pipe:1'], capture_output=True)
            self.assertEqual(decoded.returncode, 0, decoded.stderr)
            self.assertGreater(len(decoded.stdout) // 3 / 10, 3.0)
            self.assertLess(len(decoded.stdout) // 3 / 10, 4.2)
            self.assertGreater(decoded.stdout[-1], decoded.stdout[-3] + 100)
            check = subprocess.run([shutil.which('ffmpeg'), '-hide_banner', '-i', str(output),
                '-map', '0:v:0', '-map', '0:a:0', '-f', 'null', '-'], capture_output=True)
            self.assertEqual(check.returncode, 0, check.stderr)
            self.assertIn(b'1920x1080', check.stderr)
            self.assertFalse(list(Path(directory).glob('*-parts-*')))

    def test_reader_gap_and_slow_encoder_do_not_trigger_live_catchup(self):
        initial = r.Frame(64, 36, bytes((20, 20, 230, 255)) * 64 * 36, (), 1)
        blue = initial._replace(pixels=bytes((230, 20, 20, 255)) * 64 * 36)
        original_pipe = r.video_pipe
        writes = []
        def slow_pipe(command, log):
            self.assertNotIn('-use_wallclock_as_timestamps', command)
            process, stream = original_pipe(command, log)
            class SlowSink:
                def write(self, pixels):
                    writes.append(time.monotonic())
                    if len(writes) == 2:
                        time.sleep(.35)
                    return stream.write(pixels)
                def close(self):
                    stream.close()
            return process, SlowSink()
        with tempfile.TemporaryDirectory() as folder, patch.object(r, 'video_pipe', slow_pipe):
            output = Path(folder) / 'backpressure.mp4'
            timings = {}
            count, warnings = r.record_clip(shutil.which('ffmpeg'), output, initial, 20, 1.2,
                lambda updates=iter([blue]): next(updates, None), lambda: False,
                audio_factory=FixtureAudio, metrics=timings)
            self.assertFalse(warnings)
            self.assertEqual(count, 2)
            self.assertEqual(len(writes), timings['outputFrames'])
            self.assertEqual(len(writes) - count, timings['repeatedFrames'])
            self.assertGreaterEqual(timings['queuePeak'], 4)
            self.assertGreaterEqual(timings['maxPipeMs'], 330)
            self.assertGreater(timings['emptyPolls'], 0)
            self.assertNotIn('frames duplicated', output.with_suffix('.ffmpeg.log').read_text())
            decoded = subprocess.run([shutil.which('ffmpeg'), '-v', 'error', '-i', output,
                '-vf', 'scale=1:1', '-pix_fmt', 'rgb24', '-f', 'rawvideo', 'pipe:1'],
                capture_output=True, check=True).stdout
            self.assertGreaterEqual(len(decoded) // 3, 22)
            self.assertGreater(decoded[0], decoded[2] + 100)
            self.assertGreater(decoded[-1], decoded[-3] + 100)

    def test_two_second_pipe_stall_preserves_mutable_images_and_timeline(self):
        original_pipe = r.video_pipe
        pixels = bytearray((10, 20, 30, 255)) * (64 * 36)
        frame = r.Frame(64, 36, pixels, (), 1)
        queued, sent = [10], []
        def next_frame():
            pixels[0] += 1
            queued.append(pixels[0])
            return frame
        def slow_pipe(command, log):
            process, stream = original_pipe(command, log)
            class SlowSink:
                def write(self, image):
                    if not sent:
                        time.sleep(2.11)
                    sent.append(image[0])
                    return stream.write(image)
                def close(self):
                    stream.close()
            return process, SlowSink()
        with tempfile.TemporaryDirectory() as folder, patch.object(r, 'video_pipe', slow_pipe):
            timings = {}
            count, warnings = r.record_clip(shutil.which('ffmpeg'), Path(folder) / 'stall.mp4',
                frame, 60, 2.6, next_frame, lambda: False, no_audio=True, metrics=timings)
            self.assertFalse(warnings)
            self.assertGreater(count, 135)
            self.assertGreater(timings['queuePeak'], 100)
            self.assertEqual(timings['queueDrops'], 0)
            self.assertEqual(queued, [v for i, v in enumerate(sent) if not i or v != sent[i-1]])

    def test_immediate_stop_and_capture_failure_both_finish_playable_files(self):
        initial = r.Frame(64, 36, bytes((10, 30, 80, 255)) * 64 * 36, (), 1)
        with tempfile.TemporaryDirectory() as directory:
            for name, read, stop in (
                ('immediate', lambda: initial, lambda: True),
                ('failure', lambda: (_ for _ in ()).throw(RuntimeError('source failed')), lambda: False),
            ):
                output = Path(directory) / (name + '.mp4')
                count, warnings = r.record_clip(shutil.which('ffmpeg'), output, initial, 10, 0,
                    read, stop, audio_factory=FixtureAudio)
                self.assertGreater(count, 0)
                self.assertEqual(bool(warnings), name == 'failure')
                check = subprocess.run([shutil.which('ffmpeg'), '-v', 'error', '-i', str(output),
                    '-map', '0:v:0', '-map', '0:a:0', '-f', 'null', '-'], capture_output=True)
                self.assertEqual(check.returncode, 0, check.stderr)


if __name__ == '__main__':
    unittest.main(testRunner=unittest.TextTestRunner(stream=sys.stdout, verbosity=2))
