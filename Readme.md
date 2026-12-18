# Cesium IGC Viewer

Cesium IGC Viewer(CIV)은 Cesium 3D Geospatial 플랫폼을 이용한 IGC Viewer이다. 주요 기능은 IGC 파일을 읽어 비행 트랙을 3차원 공간에 투영하고, 비행을 재생하는 것이다.

참고: Cesium(세슘, Cs)은 원자번호 55번인 Silvery-Gold(은색이면서 금색) 알카리 금속이다. 주기율표에는 Caesium으로 나오는데, 둘 다 사용한다네.


## Prerequisite

빌드 및 실행을 하기 위해서는 zip 파일을 우선 풀어야 한다. 파일 개수와 용량이 커서 git에는 압축된 형태로 올리고 있다.

### cesium library

cesium-insetall\cesium-install.zip을 해당 폴더에 푼다. 빌드에 필요한 파일이 포함되어 있다.

### korea terrain

한국에 대한 3차원 데이터를 포함하고 있다. data 폴더의 korea-terrain.zip, korea-terrain-rtin.zip 파일을 압축 파일과 같은 이름의 폴더(data\korea-terrain, data\korea-terrain-rtin)에 푼다. 각 지형 파일은 NASA의 SRTM 파일을 변환한 것이다. 특히 rtin 파일은 MARGIN/RTIN 적용형 매싱 기법으로 용량을 크게 줄였고, 프로그램에서는 이것을 사용한다.

SRTM 파일은 doc\korea-srtm-download.curl 파일을 통해서 직접 받을 수 있다. 참고로 curl 파일에는 한반도 전체가 포함되어 있고, data 폴더에는 남한만 포함되어 있다.

## Build

CIV를 빌드하기 위해서는 cesium-native (Cesium Platform을 위한 C++ Library)를 우선 빌드해야 한다. 미리 빌드한 binary와 header 파일이 cesium-install 폴더에 있지만, 함께 빌드된 vcpkg가 필요하기 때문이다.

### Cesium Native

    md cesium-native
    cd cesium-native

    git clone https://github.com/CesiumGS/cesium-native ./

    cmake -B build -A x64 -DCMAKE_TOOLCHAIN_FILE="%VCPKG_ROOT%/scripts/buildsystems/vcpkg.cmake" -DCMAKE_INSTALL_PREFIX=../cesium-install
    cmake --build build --config Release
    cmake --install build --config Release

    or

    cmake --install build --config Relelase --prefix /path/to/install


### Viewer

    cmake -B build -A x64 -DCMAKE_TOOLCHAIN_FILE="%VCPKG_ROOT%\scripts\buildsystems\vcpkg.cmake" -DVCPKG_TARGET_TRIPLET=x64-windows-static-md
    cmake --build build --config Release

## Screen Capture

![IGC-Loading](./doc/capture-igc-loading.png)

![Play](./doc/capture-play.png)
