# Cesium Native + wxWidgets 3D 지형 & 패러글라이딩 뷰어 기술 문서

본 문서는 `cesium-wx-viewer` 애플리케이션의 **핵심 이론·원리**와 **전체 아키텍처 및 구현 기능**을 정리한 기술 가이드입니다.

---

## 1. 관련 이론 및 핵심 원리

### 1-1. 지구 좌표계 (WGS84, Geodetic, ECEF, ENU)
3차원 지구본 렌더링에서는 세 가지 좌표계를 목적에 맞게 변환해 사용합니다.

- **Geodetic (Cartographic) 좌표계**: 경도($\lambda$), 위도($\phi$), 타원체 고도($h$)로 표현. GPS(IGC 로그), 지도 타일, UI 좌표 표시에 적합합니다.
- **ECEF (Earth-Centered, Earth-Fixed) 직교 좌표계**: 지구 중심을 원점 $(0, 0, 0)$으로 하는 3차원 직교 좌표 $(X, Y, Z)$ (단위: 미터). WGS84 타원체(적도 반지름 $a = 6,378,137\,\text{m}$, 극 반지름 $b = 6,356,752.314\,\text{m}$) 기준으로 Geodetic ↔ ECEF 변환을 수행합니다.
- **ENU (East-North-Up) 지역 접평면 좌표계**: 지표면의 특정 지점을 원점으로 동(E), 북(N), 상(U)을 축으로 하는 지역 좌표계입니다. `GlobeCamera`는 타겟 지점의 ENU 프레임을 기준으로 Heading(방위각), Pitch(기울기), Range(거리) 및 1인칭 파일럿 시점(Pilot View)을 계산합니다.

### 1-2. 배정밀도 RTE (Relative-To-Eye) 렌더링
지구 반지름은 약 $6.37 \times 10^6\,\text{m}$이므로 OpenGL의 32비트 `float`(유효숫자 약 7자리)에 ECEF 좌표를 그대로 넘기면 지표면에서 약 **0.5m~1m 단위의 떨림(Jittering)** 이 발생합니다.

본 앱은 **RTE(Relative-To-Eye)** 방식으로 이를 해결합니다:
1. CPU에서 64비트 `double`(`glm::dmat4`)로 각 타일 및 IGC 트랙 원점의 평행이동 성분에서 카메라 ECEF 위치를 먼저 뺍니다:
   $$T_{\text{RTE}} = T_{\text{model}} - P_{\text{camera}}$$
2. 뷰 행렬은 카메라 위치를 원점 $(0, 0, 0)$에 둔 순수 회전 행렬(`getViewMatrixRte()`)만 사용합니다.
3. 카메라와 가까운 작은 오프셋으로 변환한 뒤 `glm::mat4`로 셰이더에 전달하므로, 1인칭 조종석이나 1m 근접 확대에서도 떨림이 전혀 발생하지 않습니다.

### 1-3. 3D Tiles, HLOD 및 SSE (Screen Space Error)
`cesium-native`는 **계층적 상세도(HLOD)** 트리를 매 프레임 순회합니다. 각 타일의 기하 오차(Geometric Error)를 카메라 거리·뷰포트 크기·FOV 기준으로 화면 픽셀 오차(**SSE**)로 환산해, $\text{SSE} > \text{maximumScreenSpaceError}$이면 자식 타일을 비동기 로드·교체합니다. 1인칭 Pilot View에서 FOV를 좁혀 줌인하면 `ViewState`의 FOV도 함께 좁아져 Cesium이 자동으로 더 높은 해상도의 지형·위성 타일을 불러옵니다.

### 1-4. Quantized-Mesh 1.0 및 MARTINI RTIN 적응형 메싱
`tools/srtm_to_terrain.cpp`가 생성하고 `cesium-native`가 스트리밍하는 Cesium 표준 지형 타일 포맷입니다.
- **MARTINI RTIN (Right-Triangulated Irregular Network)**: $(2^k + 1) \times (2^k + 1)$ (예: $65 \times 65$) 고도 격자에서 이진 힙 기반 상향식 오차 전파로 평지·바다는 최소 삼각형으로 생략하고 산악 능선에만 정점을 집중합니다.
  - 동일 한반도 SRTM 30m 기준, 고정 격자(`zoom 0~11`, 8,560타일 = **682.4 MB**) 대비 MARTINI RTIN(`zoom 0~12`, 33,814타일, 4배 고해상도 = **451.7 MB**, 동급 줌 고정 격자 대비 약 6배 용량 절감, T-junction 크랙 없음).
- **바이너리 구조**: Header(88B) + Zig-Zag 델타 인코딩 정점 + High-Water Mark 인덱스 + 4방향 스커트 에지 인덱스 + **Oct-Encoded Vertex Normals (Extension ID 1)**.

### 1-5. 타일 피라미드 `{z}/{x}/{y}`와 멀티 레이어 드레이핑
| 구분 | Terrain (`layer.json` / `.terrain`) | Imagery (`OSM` / `Esri`) |
| --- | --- | --- |
| 좌표계/방식 | TMS (`EPSG:4326`, 경위도) | XYZ / Slippy Map (`EPSG:3857`, Web Mercator) |
| 줌 0 타일 수 | $2 \times 1$ (`0/0/0`, `0/1/0`) | $1 \times 1$ (`0/0/0`) |
| 줌 `z` 격자 | $2^{z+1} \times 2^z$ | $2^z \times 2^z$ |
| Y축 방향 | 남(-90°) → 북(+90°) | 북(+85.05°) → 남(-85.05°) (`{reverseY}` 변환) |

`cesium-native`가 지형 정점에 `_CESIUMOVERLAY_0` UV를 생성하고, `TerrainRenderer`는 최대 2개 레이어(`GL_TEXTURE1` 기본 오버레이 + `GL_TEXTURE2` 보조 투명 오버레이)를 실시간 알파 블렌딩합니다.

### 1-6. 실시간 지형 고도 과장(Vertical Exaggeration) 및 IGC 좌표 정합
- 버텍스 셰이더에서 각 정점의 WGS84 타원체 고도 $h$를 계산해 지표 법선 방향으로 $h \times (\text{scale} - 1)$ 만큼 변위를 더해 타일 재로드 없이 60 FPS로 산악 기복을 과장합니다.
- IGC 비행 로그는 `H` 헤더(파일럿·기체·이륙장·날짜)와 `B` 레코드(UTC 시각·위경도·기압/GNSS 고도)를 파싱하며, 3D 렌더링 고도는 `(alt + geoidOffset) × terrainExaggeration × flightHeightRatio`로 지형과 정확히 정합됩니다. (2D 차트·텔레메트리는 실제 고도 `m` 그대로 표시)

---

## 2. 아키텍처 및 구현 기능

### 2-1. 프로젝트 및 데이터 디렉터리 구조
```text
cesium-wx-viewer/
├── CMakeLists.txt                     # VS_GLOBAL_VcpkgEnabled=false, Media Foundation 링크, DLL 자동 배포
├── cmake/CopyRuntimeDeps.cmake        # 직접·간접 런타임 DLL 자동 복사 스크립트
├── data/
│   ├── srtm/                          # 원본 SRTMGL1 30m .hgt.zip (27개, 한반도 전역)
│   ├── korea-terrain-rtin/            # MARTINI RTIN Quantized-Mesh 1.0 (zoom 0~12, layer.json)
│   ├── korea-terrain/                 # 고정 격자 Quantized-Mesh 1.0 (zoom 0~11)
│   ├── imagery/
│   │   ├── osm/{z}/{x}/{y}.png        # OpenStreetMap 디스크 캐시
│   │   └── esri/{z}/{x}/{y}.jpg       # Esri Satellite 디스크 캐시
│   ├── cache/cesium-ion-cache.sqlite  # Cesium Ion SQLite 캐시 DB
│   ├── example/                       # 패러글라이딩 샘플 IGC 파일
│   ├── viewer_settings.json           # 사용자 설정·창 위치 영속화 파일
│   └── capture_YYYYMMDD_HHMMSS.mp4    # 녹화된 H.264 MP4 동영상 출력
├── src/
│   ├── core/
│   │   ├── TaskProcessor.hpp/.cpp     # CesiumAsync::ITaskProcessor 멀티스레드 풀
│   │   ├── GlobeCamera.hpp/.cpp       # WGS84 ENU 오빗/팬/줌, 1인칭 Pilot 시점, RTE 행렬
│   │   ├── OsmDiskCacheAccessor.*     # OSM(imagery/osm) & Esri(imagery/esri) 디스크 캐시
│   │   ├── TilePrefetcher.hpp/.cpp    # libcurl 백그라운드 영역 타일 사전 다운로드(이어받기)
│   │   ├── TerrainEngine.hpp/.cpp     # Tileset, SQLite 캐시, 듀얼 오버레이, 지형 고도 쿼리
│   │   ├── IgcTrack.hpp/.cpp          # IGC 파서, 시간 보간, Look-Ahead 방위각, 다중 트랙
│   │   └── ViewerSettings.hpp/.cpp    # RapidJSON 기반 설정·창 위치 저장/복원
│   ├── render/
│   │   ├── GLTileMesh.hpp             # CPU/GPU 타일 메시 및 오버레이 리소스 구조체
│   │   ├── GLRendererResources.*      # IPrepareRendererResources OpenGL 3.3 구현
│   │   ├── TerrainRenderer.hpp/.cpp   # 지형(고도과장/대기안개/멀티오버레이), IGC, 3D 글라이더 렌더러
│   │   └── VideoRecorder.hpp/.cpp     # Windows Media Foundation 30fps H.264 MP4 인코더
│   └── ui/
│       ├── GLViewport.hpp/.cpp        # 4x MSAA wxGLCanvas, Fly-To, 지형 충돌 방지, 30fps 캡처
│       ├── AltitudeProfilePanel.*     # 2D 고도 차트, 재생바, 카메라/트랙/고도 비율 컨트롤
│       ├── FlightControlFrame.*       # FLOAT_ON_PARENT 플로팅 재생·정보 창(접기/펼치기)
│       ├── MainFrame.hpp/.cpp         # 메뉴, 툴바, Prefetch/Ion 다이얼로그, 창 크기 잠금
│       └── App.cpp                    # wxApp 진입점 및 다중 커맨드라인 .igc 인자 지원
└── tools/
    └── srtm_to_terrain.cpp            # SRTM .hgt/.hgt.zip -> Quantized-Mesh 1.0 변환 CLI
```

### 2-2. 네트워크 & 2단 캐시 파이프라인
```text
Cesium Tileset / RasterOverlay 요청
   │
   ▼
OsmDiskCacheAccessor
   ├─ tile.openstreetmap.org/{z}/{x}/{y}.png ──▶ data/imagery/osm/{z}/{x}/{y}.png
   ├─ server.arcgisonline.com/.../tile/{z}/{y}/{x} ──▶ data/imagery/esri/{z}/{x}/{y}.jpg
   │    ├─ 디스크 존재 ──▶ 즉시 반환 (100% 오프라인 동작)
   │    └─ 미존재 ──▶ 하위 Accessor 요청 후 원자적(.tmp → rename) 저장
   │
   ▼ (그 외 모든 요청: Cesium Ion, file:/// 등)
CachingAssetAccessor + SqliteCache (data/cache/cesium-ion-cache.sqlite, 최대 32,768 항목)
   │
   ▼
CurlAssetAccessor (HTTP/HTTPS 및 file:/// 로컬 파일 읽기)
```

### 2-3. 주요 구현 기능 요약
- **지형 소스 선택 & 시작 시 자동 폴백**:
  - 상단 `Terrain:` 드롭다운(`Local Korea SRTM`, `Cesium Ion Terrain`, `Custom URL / File`)으로 실시간 전환 및 설정 저장.
  - 시작 시 저장된 소스가 유효하지 않으면 `Local Korea SRTM (RTIN → Grid)` → `Cesium Ion` → `Custom URL` 순으로 자동 폴백해 항상 화면 출력을 보장합니다.
- **멀티 레이어 오버레이 & 오프라인 관리**:
  - Primary Overlay 6종: `OpenStreetMap (Cache)`, `Esri Satellite (Cache)`, `Local OSM (Offline)`, `Local Esri (Offline)`, `Cesium Ion Bing`, `None (Elevation)`.
  - Secondary Overlay 블렌딩: `Esri Place Labels & Borders`, `OpenStreetMap Translucent (45%)`.
  - `File -> Prefetch Offline Map Tiles...`: IGC 비행 구역(+15km), 현재 카메라, 한반도 전역 등 지정 영역의 OSM/Esri 타일을 사전 다운로드(기존 타일 자동 스킵).
- **렌더링 품질 & 카메라 조작**:
  - 4× MSAA 안티앨리어싱, 거리·고도 연동 대기 안개(`View -> Atmospheric Fog / Haze`), 방향광 셰이딩, 와이어프레임, SSE 품질 선택.
  - `0.65초` Cubic Ease-in-out 부드러운 Fly-To 보간 및 `Tileset::sampleHeightMostDetailed()` 기반 저고도 카메라 지형 충돌 방지.
  - 실시간 지형 고도 과장(`Terrain(x): 0.5x~4.0x`) 및 비행 고도 비율(`Flight(x): 0.5x~2.0x`), 지오이드 오프셋(`Geoid: -200~+200m`).
- **패러글라이딩 IGC 재생·분석 (`FlightControlFrame`)**:
  - `FLOAT_ON_PARENT` 독립 플로팅 창(이동·리사이즈·최소화·`Collapse`/`Expand` 접기/펼치기, 메인 창과 플로팅 창 위치·크기 모두 `viewer_settings.json`에 저장·복원).
  - 다중 `.igc` 파일 동시 로드·비교(`Open IGC...`, `Add IGC Flight Log...`), 파일럿별 색상 / 고도별 / 상승률(Vario) 색상 모드.
  - 인터랙티브 2D 고도 프로파일 차트(클릭/드래그 스크러빙), 3D 글라이더 마커, 지난 트랙 보기(`Future: On / Dimmed / Off`).
  - 카메라 모드 4종(`Free`, `Follow Orbit`, `Chase 3rd`, `Pilot 1st`):
    - `Chase`/`Pilot`에서 Look-Ahead(4~45초) + EMA 각속도 제한(`45°/s`) 스무딩 + `Lock Hdg`로 고속 써멀링 시 흔들림 방지.
    - `Pilot 1st`에서 마우스 드래그로 콕핏 둘러보기, 마우스 휠로 광학 FOV 줌(`15°~105°`).
- **30fps H.264 MP4 동영상 녹화**:
  - 상단 **`Record` / `Stop Rec`** 버튼(`F9`)으로 3D 지도 화면을 `data/capture_YYYYMMDD_HHMMSS.mp4`에 30fps H.264로 저장.
  - 녹화 중 창 크기 자동 잠금 및 상태바 `REC MM:SS (프레임 수)` 실시간 표시.
- **SRTM → Quantized-Mesh 1.0 변환 CLI (`srtm_to_terrain.exe`)**:
  - 예: `srtm_to_terrain.exe --input data/srtm --output data/korea-terrain-rtin --mode rtin --max-zoom 12 --grid 65 --error 5.0`
