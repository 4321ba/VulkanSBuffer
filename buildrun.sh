#!/bin/bash
# kilépünk, ha bármelyik command failel
set -e
# setupoljuk a vulkan env-et
source ~/system/temporary/vulkanlab/vulkansdk/1.4.341.1/setup-env.sh
# hozzuk létre a build mappát - ha már létezne, akkor nem csinál semmit parancs
mkdir -p build
# lépjünk bele a build mappába
cd build
# generáljuk ki cmake-kel a build fájlokat a szülő könyvtárból
cmake ..
# letöröljük az előzőt, ha le lett cserélve valami, akkor újrafordítsa
#make clean
# buildeljük a programot
make
#visszalépünk a wd mappájába
cd ..
cd wd
#futtatjuk a programot
../build/vulkan*
