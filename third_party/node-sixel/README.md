# Embedded node-sixel decoder

`decoder.hpp` and `decoder.cpp` come from `wasm/decoder.cpp` of [node-sixel](https://github.com/jerch/node-sixel) (`0.16.0`, commit `9d85f2b7a1217e6aadee3e50115836bd4de1247f`), under the MIT license in [`../licenses/node-sixel.txt`](../licenses/node-sixel.txt). How bands are decoded and colors converted is unchanged. Different are:

- The state is in a class instead of file-level variables, so that several pictures can be decoded at the same time.
- The input is read where it is instead of from a fixed buffer, and the lines of a band grow with its width instead of taking the largest width from the start.
- The interface for WebAssembly and the mode that cuts pictures to the announced size are left out.
