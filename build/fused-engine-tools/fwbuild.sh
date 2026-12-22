#!/bin/sh
# Build TREE's firmware with the JieLi toolchain in the m1build container, natively (as CI does): build/fwbuild.sh TREE LOG
T=$(cd "$1" && pwd); shift
docker run --rm --platform linux/amd64 -v "$T:/w" -v "$HOME/.jieli:/j:ro" -w /w -e JIELI_DOCKER=0 -e JIELI_TOOLCHAIN=/j/toolchain -e AC79_SDK=/j/ac79-sdk "$@" m1build python3 tools/build.py
