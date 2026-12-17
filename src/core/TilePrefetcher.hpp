#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

enum class PrefetchProvider {
    OpenStreetMap = 0,
    EsriWorldImagery = 1
};

struct PrefetchRequest {
    PrefetchProvider provider = PrefetchProvider::OpenStreetMap;
    std::filesystem::path imageryRootDir;
    double minLonDeg = 126.0;
    double maxLonDeg = 129.0;
    double minLatDeg = 36.0;
    double maxLatDeg = 38.0;
    int minZoom = 8;
    int maxZoom = 12;
};

struct PrefetchProgress {
    size_t total = 0;
    size_t downloaded = 0;
    size_t skipped = 0;
    size_t failed = 0;
    bool running = false;
    bool cancelled = false;
};

class TilePrefetcher {
public:
    TilePrefetcher() = default;
    ~TilePrefetcher();

    TilePrefetcher(const TilePrefetcher&) = delete;
    TilePrefetcher& operator=(const TilePrefetcher&) = delete;

    static size_t estimateTileCount(const PrefetchRequest& req);

    bool start(const PrefetchRequest& req);
    void cancel();
    void wait();

    PrefetchProgress getProgress() const;

private:
    struct TileJob {
        int z;
        int x;
        int y;
    };

    static void computeZoomBounds(
        double minLon,
        double maxLon,
        double minLat,
        double maxLat,
        int z,
        int& outMinX,
        int& outMaxX,
        int& outMinY,
        int& outMaxY);

    std::vector<std::thread> _workers;
    std::vector<TileJob> _jobs;
    std::atomic<size_t> _nextIndex{0};
    std::atomic<size_t> _total{0};
    std::atomic<size_t> _downloaded{0};
    std::atomic<size_t> _skipped{0};
    std::atomic<size_t> _failed{0};
    std::atomic<bool> _cancel{false};
    std::atomic<bool> _running{false};
    std::atomic<int> _activeWorkers{0};
};
