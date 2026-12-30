# syntax=docker/dockerfile:1
FROM ubuntu:26.10 AS build
ARG BUILD_JOBS=2
RUN apt-get update && apt-get install -y --no-install-recommends \
    build-essential cmake pkg-config ca-certificates curl bzip2 zlib1g-dev python3 \
    qt6-base-dev qt6-tools-dev qt6-tools-dev-tools libx11-dev \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /tmp
RUN curl --fail --location --retry 3 --output qmmp.tar.bz2 \
    https://qmmp.ylsoftware.com/files/qmmp/2.3/qmmp-2.3.3.tar.bz2 \
    && echo "51c964e9e685cf67266b2e8e3135ee4504b6bf6b2283f46bbfd4abe36ae3690d  qmmp.tar.bz2" | sha256sum --check \
    && tar -xjf qmmp.tar.bz2 \
    && cmake -S qmmp-2.3.3 -B qmmp-build -DCMAKE_BUILD_TYPE=Release -DUSE_SKINNED=OFF \
    && cmake --build qmmp-build --target libqmmp --parallel "${BUILD_JOBS}"
WORKDIR /project
COPY CMakeLists.txt COPYING ./
COPY src/ src/
COPY tests/ tests/
COPY vendor/ vendor/
RUN cmake -S . -B /build -DCMAKE_BUILD_TYPE=Release -DATARI_BUILD_PLUGIN=ON \
    -DBUILD_TESTING=ON -DCMAKE_SKIP_RPATH=ON \
    -DQMMP_LIBRARY=/tmp/qmmp-build/src/qmmp/libqmmp.so.2.3.3 \
    && cmake --build /build --parallel "${BUILD_JOBS}" \
    && ctest --test-dir /build --output-on-failure \
    && readelf -d /build/libatariaudio.so | grep -F 'Shared library: [libqmmp.so.2]' \
    && LD_LIBRARY_PATH=/tmp/qmmp-build/src/qmmp ldd -r /build/libatariaudio.so > /tmp/link-check.txt \
    && cat /tmp/link-check.txt && ! grep -E 'not found|undefined symbol' /tmp/link-check.txt
FROM scratch AS artifacts
COPY --from=build /build/libatariaudio.so /libatariaudio.so
COPY --from=build /build/qmmp-atari-helper /qmmp-atari-helper
COPY --from=build /project/COPYING /COPYING
COPY --from=build /project/vendor/README.md /licenses/README.md
COPY --from=build /project/vendor/AtariAudio/LICENSE /licenses/AtariAudio-LICENSE
COPY --from=build /project/vendor/qmmp-2.3.3/COPYING /licenses/qmmp-COPYING
COPY --from=build /project/vendor/qmmp-2.3.3/AUTHORS /licenses/qmmp-AUTHORS
