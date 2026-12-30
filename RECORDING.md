# Recording gameplay

Start the mod with the normal launcher. Open `Record-KaneLynch2-VR.cmd` from the same directory. Leave its window open. The script waits for your keys. It does not start the game or record in the background before you request a clip.

| Shortcut | Action |
| --- | --- |
| Ctrl+F10 | Start a new clip |
| Ctrl+F11 | Stop and save, then wait for the next clip |
| Ctrl+F12 | Save any active clip and close the recorder |

Wait for **Saved** before closing the window. Each clip has its own filename in the `recordings` directory next to the script. Allow a few seconds for the first frame. The default is a left-eye H.264 MP4 at 1920×1080 and 60 FPS. A separate writer encodes video at a constant frame rate. Saving copies the video stream and synchronizes audio. Optional opencv-python reduces pipe bandwidth and lets the memory queue absorb about 2.4 seconds of encoder stalls at 60 FPS. The recorder status shows inputFrames, repeatedFrames, queueDrops and maxFrameGapMs. A repeated frame holds the previous image until a new one is available. Capture follows the verified game output when available and otherwise uses the Windows default playback device. It includes other audio playing on that device. It does not record the microphone.

## Optional dependencies

Only recording needs Python 3.10 or newer on Windows, NumPy, SoundCard and FFmpeg. Install Python with the `python` command available in PATH. Run `python -m pip install numpy soundcard` in a terminal. Use a full FFmpeg build with libx264 in PATH for software encoding. The recorder also checks for FFmpeg in Virtual Desktop Streamer and tests NVIDIA NVENC before use.

For silent video, run the following in the package directory.

```powershell
python -B tools-read/record-vr.py --package . --hotkeys --manual --no-audio --fps 60
```

## Troubleshooting

- If the recorder cannot find the game, start a mission with the current VR mod and press Ctrl+F10 again. Logging can stay off. Close extra VR game sessions before recording.
- If an older recorder owns the shortcuts, stop and save with Ctrl+F11, press Ctrl+F12 and open the new recorder.
- If the host does not respond, check that the headset is awake and launch both the game and recorder from this version. Upgrade the host and recorder together. The last clip’s `.ffmpeg.log` includes a short timing summary even with game logging off. A high maxPipeMs indicates a slow encoder or pipe. A large maxFrameGapMs with low maxPipeMs points to a gap in the incoming frames or recorder scheduling.
- If the wrong audio device is selected, use `python tools-read/record-vr.py --list-audio-devices` and add `--audio-device "Device name"` to the command above in place of `--no-audio`.
- To keep clips after uninstalling or changing computers, copy the recordings folder to your preferred location.
