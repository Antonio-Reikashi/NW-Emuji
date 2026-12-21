NXEmuji-Core, the Nintendo Switch core of NW-Emuji (NXCore.framework).

Vendor/eden      source tree of the framework: Eden (provenance.json) with our changes; MODIFICATIONS.txt lists them
Tools/           build_engine.py builds NXCore.xcframework, build_deps.py the FFmpeg libraries it links
Vendor/packages  the other dependencies, pinned by URL and SHA-512 in Vendor/eden/cpmfile.json
Vendor/archives  the FFmpeg source archive, pinned in Tools/build_deps.py

The core runs the CPU on an interpreter: the code emitters of its CPU library are not compiled and the framework asks
for no executable memory. It opens unencrypted package containers only (NUP, and ZNUP, the app's compressed copies). It
holds no keys and no system software; system services and fonts are replaced by its own. FFmpeg decodes VP8 and VP9,
VideoToolbox decodes H.264. Vulkan runs on the app's own driver
over Metal (OpenPS2/MetalDriver).

    python3 Tools/build_engine.py --sdk iphoneos --sdk iphonesimulator

The app's C interface is Vendor/eden/src/nx_core/nx_core.h.
