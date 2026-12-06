#!/bin/bash

set -e

if [ -z "${1}" ] || ! [ -z "${2}" ]
then
    echo "ERROR: Invalid arguments"
    echo "Usage: setup_cef.sh PATCHED_CEF_TARBALL"
    exit 1
fi

CEFTARBALL="${1}"

if [ -e ./cef ]
then
    echo "./cef already exists!"
    exit 1
fi

if ! [ -f "${CEFTARBALL}" ]
then
    echo "ERROR: Given CEF tarball path '${CEFTARBALL}' is not a file"
    exit 1
fi

ARCH=`uname -m`

if [ "$ARCH" == "x86_64" ] || [[ "$ARCH" =~ ^i[3-7]86$ ]]
then
    CMAKEFLAGS=""
elif [ "$ARCH" == "armv7l" ]
then
    CMAKEFLAGS="-DPROJECT_ARCH=arm"
elif [ "$ARCH" == "aarch64" ]
then
    CMAKEFLAGS="-DPROJECT_ARCH=arm64"
else
    echo "ERROR: Unsupported architecture"
    exit 1
fi

echo "Extracting CEF"
mkdir cef
tar xf "${CEFTARBALL}" -C cef --strip-components 1

echo "Building CEF DLL wrapper"

# Optional environment variables: SETUP_CEF_BUILD_TYPES (default "Release Debug") selects the
# wrapper builds, for example "Release" if only 'make release' is used. SETUP_CEF_JOBS (default 2)
# is the number of parallel compile jobs.
BUILD_TYPES="${SETUP_CEF_BUILD_TYPES:-Release Debug}"
JOBS="${SETUP_CEF_JOBS:-2}"

for BUILD_TYPE in ${BUILD_TYPES}
do
    if [ "${BUILD_TYPE}" == "Release" ]
    then
        BUILD_DIR=cef/releasebuild
    elif [ "${BUILD_TYPE}" == "Debug" ]
    then
        BUILD_DIR=cef/debugbuild
    else
        echo "ERROR: Unknown build type '${BUILD_TYPE}' in SETUP_CEF_BUILD_TYPES"
        exit 1
    fi
    mkdir "${BUILD_DIR}"
    pushd "${BUILD_DIR}"
    cmake -DCMAKE_BUILD_TYPE="${BUILD_TYPE}" $CMAKEFLAGS ..
    make -j"${JOBS}" libcef_dll_wrapper
    popd
done

echo "CEF DLL wrapper successfully built"
