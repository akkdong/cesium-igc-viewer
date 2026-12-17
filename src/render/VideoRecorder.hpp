#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <future>
#include <mutex>
#include <queue>
#include <string>
#include <thread>
#include <vector>

class VideoRecorder {
public:
    VideoRecorder() = default;
    ~VideoRecorder();

    VideoRecorder(const VideoRecorder&) = delete;
    VideoRecorder& operator=(const VideoRecorder&) = delete;

    bool start(
        const std::filesystem::path& outputPath,
        int width,
        int height,
        int fps = 30,
        std::string* outError = nullptr);

    // Pushes a bottom-up GL_BGRA frame (width * height * 4 bytes) with timestamp in seconds
    void submitFrameBgra(std::vector<uint8_t>&& bgraPixels, double timestampSeconds);

    void stop();

    bool isRecording() const { return _recording.load(); }
    int getWidth() const { return _width; }
    int getHeight() const { return _height; }
    int getFps() const { return _fps; }
    uint64_t getEncodedFrameCount() const { return _encodedFrames.load(); }
    double getElapsedSeconds() const { return _lastTimestampSec.load(); }
    std::filesystem::path getOutputPath() const { return _outputPath; }

private:
    struct FramePacket {
        std::vector<uint8_t> bgra;
        int64_t pts100ns = 0;
    };

    void encoderThreadMain(std::promise<std::string>* initPromise);

    std::filesystem::path _outputPath;
    int _width = 0;
    int _height = 0;
    int _fps = 30;

    std::thread _worker;
    std::mutex _queueMutex;
    std::condition_variable _queueCv;
    std::queue<FramePacket> _queue;

    std::atomic<bool> _recording{false};
    std::atomic<bool> _stopRequested{false};
    std::atomic<uint64_t> _encodedFrames{0};
    std::atomic<double> _lastTimestampSec{0.0};
};
