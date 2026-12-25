# For Xcode's simulator, on a Mac with Apple silicon. DEVELOPER_DIR must name Xcode: tools/xcode.sh.
set(CMAKE_SYSTEM_NAME iOS)
set(CMAKE_OSX_SYSROOT iphonesimulator)
set(CMAKE_OSX_ARCHITECTURES arm64)
set(CMAKE_OSX_DEPLOYMENT_TARGET 17.0 CACHE STRING "")   # CAMetalDisplayLink
