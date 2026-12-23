FROM devkitpro/devkita64:20260219

ARG TARGETARCH
ARG JOBS=6
ARG LLVM=19
ARG DXC_TAG=v1.8.2407
ARG DXC_LINUX_X64=https://github.com/microsoft/DirectXShaderCompiler/releases/download/v1.8.2407/linux_dxc_2024_07_31.x86_64.tar.gz
ARG DXC_LINUX_X64_SHA256=b58725ac191df0686994fb9d54d27ee8dd3f180b023d562733112a499ea1195c
ARG SPIRV_CROSS_COMMIT=d72d059

RUN apt-get update && apt-get install -y --no-install-recommends \
      ca-certificates curl git gnupg glslang-tools python3-venv xz-utils \
 && curl -fsSL https://apt.llvm.org/llvm-snapshot.gpg.key | gpg --dearmor -o /usr/share/keyrings/llvm.gpg \
 && echo "deb [signed-by=/usr/share/keyrings/llvm.gpg] http://apt.llvm.org/bookworm/ llvm-toolchain-bookworm-${LLVM} main" \
      > /etc/apt/sources.list.d/llvm.list \
 && apt-get update && apt-get install -y --no-install-recommends clang-${LLVM} lld-${LLVM} \
 && rm -rf /var/lib/apt/lists/* \
 && ln -s /usr/bin/clang-${LLVM} /usr/local/bin/clang && ln -s /usr/bin/clang++-${LLVM} /usr/local/bin/clang++ \
 && ln -s /usr/bin/ld.lld-${LLVM} /usr/local/bin/ld.lld

RUN python3 -m venv /opt/venv \
 && /opt/venv/bin/pip install --no-cache-dir xxhash numpy pillow capstone

RUN set -eux; mkdir -p /opt/dxc/bin /opt/dxc/lib; \
    if [ "$TARGETARCH" = amd64 ]; then \
      curl -fsSL -o /tmp/dxc.tar.gz "$DXC_LINUX_X64"; \
      echo "$DXC_LINUX_X64_SHA256  /tmp/dxc.tar.gz" | sha256sum -c -; \
      mkdir /tmp/dxc && tar -xzf /tmp/dxc.tar.gz -C /tmp/dxc; \
      cp /tmp/dxc/bin/dxc /opt/dxc/bin/dxc-linux; cp -P /tmp/dxc/lib/libdxcompiler.so* /opt/dxc/lib/; \
    else \
      git clone --depth 1 --branch "$DXC_TAG" --recurse-submodules --shallow-submodules \
        https://github.com/microsoft/DirectXShaderCompiler.git /tmp/dxc; \
      cmake -S /tmp/dxc -B /tmp/dxc/build -G Ninja -C /tmp/dxc/cmake/caches/PredefinedParams.cmake \
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
        -DLLVM_ENABLE_ASSERTIONS=OFF -DHLSL_INCLUDE_TESTS=OFF -DLLVM_INCLUDE_TESTS=OFF -DCLANG_INCLUDE_TESTS=OFF \
        -DSPIRV_BUILD_TESTS=OFF -DSPIRV_WERROR=OFF -DLLVM_ENABLE_WERROR=OFF; \
      ninja -C /tmp/dxc/build -j "$JOBS" dxc dxcompiler; \
      cp /tmp/dxc/build/bin/dxc /opt/dxc/bin/dxc-linux; cp -P /tmp/dxc/build/lib/libdxcompiler.so* /opt/dxc/lib/; \
    fi; \
    rm -rf /tmp/dxc /tmp/dxc.tar.gz; \
    LD_LIBRARY_PATH=/opt/dxc/lib /opt/dxc/bin/dxc-linux --version

RUN set -eux; git clone https://github.com/KhronosGroup/SPIRV-Cross.git /tmp/spirv-cross; \
    git -C /tmp/spirv-cross checkout "$SPIRV_CROSS_COMMIT"; \
    cmake -S /tmp/spirv-cross -B /tmp/spirv-cross/build -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
      -DSPIRV_CROSS_ENABLE_TESTS=OFF -DSPIRV_CROSS_SHARED=OFF -DSPIRV_CROSS_ENABLE_C_API=OFF; \
    ninja -C /tmp/spirv-cross/build -j "$JOBS" spirv-cross; \
    install -m 755 /tmp/spirv-cross/build/spirv-cross /usr/local/bin/spirv-cross; \
    rm -rf /tmp/spirv-cross; spirv-cross --revision

RUN apt-get update && apt-get install -y --no-install-recommends pkg-config libx11-xcb-dev libwayland-dev zstd \
 && rm -rf /var/lib/apt/lists/*

RUN /opt/venv/bin/pip install --no-cache-dir cryptography backports.zstd

ENV PATH=/opt/venv/bin:$PATH
WORKDIR /gtav-nx
ENTRYPOINT ["bash", "-c", "[ -f /gtav-nx/tools/docker/build.sh ] || { echo 'Give the repository to Docker as /gtav-nx, no other path works: run this in its folder with -v \"$PWD:/gtav-nx\" (docs/building-gtav.md, \"Docker by hand\").' >&2; exit 1; }; exec bash /gtav-nx/tools/docker/build.sh \"$@\"", "build"]
