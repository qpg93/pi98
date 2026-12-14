# picojson

`picojson.h` and `LICENSE` are from [picojson at commit 111c9be](https://github.com/kazuho/picojson/tree/111c9be5188f7350c2eac9ddaedd8cca3d7bf394). The bundled copy lets Pi98 parse JSON on C++98 systems without installing libraries or downloading dependencies at build time.

Local change: use an exact floating-point literal for 2^53 instead of a `long long` expression, so the header compiles in strict C++98 mode.
