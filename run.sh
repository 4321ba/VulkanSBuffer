#!/bin/bash
# kilépünk, ha bármelyik command failel
set -e
# setupoljuk a vulkan env-et
source ~/system/temporary/vulkanlab/vulkansdk/1.4.341.1/setup-env.sh
#visszalépünk a wd mappájába
cd wd
#futtatjuk a programot
../build/vulkan*
