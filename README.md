# bad-apple-c

this project started with a simple goal: to play the iconic "bad apple!!" music video as ascii art in a terminal. it has since evolved into a general-purpose tool for converting any mp4 video into a custom, compressed ascii format (`.avascii`) and playing it back with synchronized audio.

## features

- converts mp4 videos to a custom `avascii` format with run-length encoding.
- preserves audio, resampled to 44.1khz mono 16-bit pcm.
- plays `avascii` files in the terminal with synchronized audio.
- includes a `makefile` for easy building.
- provides a nix flake for a reproducible development environment.

## dependencies

- ffmpeg libraries (`libavformat`, `libavcodec`, `libavutil`, `libswscale`, `libswresample`)
- a c compiler (e.g., `clang` or `gcc`)
- `make`

## building

if you have nix installed with flakes enabled, you can enter a development shell with all dependencies ready:

```bash
nix develop
```

once in the shell, or if you have the dependencies installed manually, build the project using the `makefile`:

```bash
make
```

this will create two executables in the root directory: `mp4_to_avascii` (the converter) and `ascii_player` (the player).

## usage

### converting a video

```bash
./mp4_to_avascii <input.mp4> <output.avascii> <width> <height> [fps] [ascii_ramp]
```

- `width`/`height`: the dimensions of the output ascii art.
- `fps`: optional frames per second. defaults to the source video's fps.
- `ascii_ramp`: optional string of characters used for brightness mapping.

### playing a video

```bash
./ascii_player <file.avascii> [--no-audio] [--slow n]
```

- `--no-audio`: disable audio playback.
- `--slow n`: an integer to slow down playback (e.g., `2` for half speed).

### makefile targets

the `makefile` includes targets to convert the example video with different settings:

```bash
make bad_apple
make bad_apple_ultra
make bad_apple_smooth
```

## controls

- `ctrl+c` to exit the player. 