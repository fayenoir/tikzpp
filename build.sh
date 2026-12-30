#!/bin/sh
# Linux / macOS:  ./build.sh           builds tex/tikzpp_core.so (in-process engine) and tex/tikzpp (program)
#                 ./build.sh --asan    also builds build/tikzpp_asan for the fuzz tests
#                 ./build.sh --windows cross-compiles tex/tikzpp_core.dll and tex/tikzpp.exe (needs mingw-w64)
set -e
cd "$(dirname "$0")"
mkdir -p tex build
if [ "$1" = "--windows" ]; then
  x86_64-w64-mingw32-g++ -O2 -s -std=c++17 -shared -DFD_MODULE src/tikzpp.cpp -o tex/tikzpp_core.dll -static -lpsapi
  x86_64-w64-mingw32-g++ -O2 -s -std=c++17 -DFD_CLI src/tikzpp.cpp -o tex/tikzpp.exe -static
  echo "built tex/tikzpp_core.dll and tex/tikzpp.exe"
  exit 0
fi
if [ "$(uname)" = "Darwin" ]; then SH="-dynamiclib -undefined dynamic_lookup"; else SH="-shared -fPIC -fvisibility=hidden"; fi
g++ -O2 -std=c++17 -pthread $SH -DFD_MODULE src/tikzpp.cpp -o tex/tikzpp_core.so -ldl
g++ -O2 -std=c++17 -pthread -DFD_CLI src/tikzpp.cpp -o tex/tikzpp
echo "built tex/tikzpp_core.so and tex/tikzpp"
if [ "$1" = "--asan" ]; then
  g++ -O1 -g -std=c++17 -fsanitize=address,undefined -fno-sanitize-recover=undefined -DFD_CLI src/tikzpp.cpp -o build/tikzpp_asan
  echo "built build/tikzpp_asan"
fi
