# To be sourced by what builds for iOS: Xcode has its SDKs, the command line tools alone do not.
if ! xcrun --sdk iphoneos --show-sdk-path >/dev/null 2>&1; then
    export DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer
    xcrun --sdk iphoneos --show-sdk-path >/dev/null 2>&1 || { echo "building for iOS needs Xcode, with its iOS platform"; exit 1; }
fi
