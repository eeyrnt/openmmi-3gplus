# Adapter framing spike

**Throwaway code, simulated data only.** It checks that the CPC200-CCPA message framing can be parsed by small, portable C suited to a little-endian head unit.

Run `./run.sh` (needs a C compiler, Python 3 and FFmpeg).

- `mock.py` wraps a generated H.264 clip in adapter-style messages, with dummy audio between frames.
- `host.c` reassembles them from arbitrary transfer sizes and writes the H.264 back out.

A pass means the output is byte-identical to the input. It says nothing about a real adapter, an iPhone, or speed on the MMI. Do not use this parser in a car.

The message layout follows [node-CarPlay](https://github.com/rhysmorgan134/node-CarPlay). No code was copied from it.
