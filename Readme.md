# Cesium IGC Viewer

Cesium IGC Viewer(CIV)은 Cesium 3D Geospatial 플랫폼을 이용한 IGC Viewer이다. 주요 기능은 IGC 파일을 읽어 비행 트랙을 3차원 공간에 투영하고, 비행을 재생하는 것이다.

참고: Cesium(세슘, Cs)은 원자번호 55번인 Silvery-Gold(은색이면서 금색) 알카리 금속이다. 주기율표에는 Caesium으로 나오는데, 둘 다 사용한다네.


## Build

CIV를 빌드하기 위해서는 cesium-native (Cesium Platform을 위한 C++ Library)를 우선 빌드해야 한다. 미리 빌드한 binary와 header 파일이 cesium-install 폴더에 있지만, 함께 빌드된 vcpkg가 필요하기 때문이다.

### Cesium Native

    md cesium-native
    cd cesium-native

    git clone https://github.com/CesiumGS/cesium-native ./

    cmake -B build -A x64 -DCMAKE_TOOLCHAIN_FILE="%VCPKG_ROOT%/scripts/buildsystems/vcpkg.cmake" --install cesium-install
    cmake --build build --config Release
    cmake --install build


### Viewer

    cmake -B build -A x64 -DCMAKE_TOOLCHAIN_FILE="%VCPKG_ROOT%\scripts\buildsystems\vcpkg.cmake" -DVCPKG_TARGET_TRIPLET=x64-windows-static-md
    cmake --build build --config Release
