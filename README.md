# Square Corners

A Mac OS 8/9 extension that stops the system rounding the corners of the screen.

**Version 1.1.** In use on Mac OS 9, 1.0 squared the corners after
startup, but lost them on a resolution switch. 1.1 fixes that in an emulated
test; it has not yet run on Mac OS 9 itself.

## Install
1. Drag "Square Corners" onto the closed System Folder (it goes in Extensions).
2. Restart. The corners should be square once the Finder appears.

To remove it, drag it out and restart. If the Mac will not start, hold Shift
during startup to disable extensions. It changes nothing on disk.

## If something stays round
Switch resolution, then run "Corner Probe". It is read-only and saves "Corner Probe.txt" beside itself.

## How it works
- Menu bar: clears the low-memory byte at $0B3E, the source of
  Gestalt 'misc' bit 2 (gestaltSquareMenuBar).
- Desktop: adds the missing corners back to GrayRgn and clears roundedDevice
  in each screen's gdFlags.
- The Display Manager redoes the rounding on resolution changes, and copies the
  result into a private port. So FrameRoundRect and EraseRoundRect are patched
  to draw square when given exactly a screen's rectangle and the system's corner
  sizes. All other calls are untouched.
- A jGNEFilter clears the menu bar byte, redraws the bar, and repairs the desktop
  if anything gets past the patches.

It does nothing in the Classic environment or before Mac OS 8.

## Build
Needs Retro68 (68K target).

    cmake -S . -B build -DCMAKE_TOOLCHAIN_FILE=<toolchain>/m68k-apple-macos/cmake/retro68.toolchain.cmake
    cmake --build build
    python3 -I tests/emulate.py build/SquareCorners.flt    # needs unicorn, numpy
