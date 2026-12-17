#include "render/VideoRecorder.hpp"

#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstring>

using Microsoft::WRL::ComPtr;

namespace {

constexpr size_t kMaxQueuedFrames = 12;

std::string hrToString(HRESULT hr) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "HRESULT 0x%08lX", static_cast<unsigned long>(hr));
    return std::string(buf);
}

} // namespace

VideoRecorder::~VideoRecorder() {
    stop();
}

bool VideoRecorder::start(
    const std::filesystem::path& outputPath,
    int width,
    int height,
    int fps,
    std::string* outError) {
    stop();

    // H.264 requires even dimensions
    _width = width & ~1;
    _height = height & ~1;
    _fps = std::clamp(fps, 1, 30);

    if (_width < 64 || _height < 64) {
        if (outError) *outError = "Viewport is too small to record video.";
        return false;
    }

    std::error_code ec;
    std::filesystem::create_directories(outputPath.parent_path(), ec);
    _outputPath = outputPath;

    _stopRequested.store(false);
    _encodedFrames.store(0);
    _lastTimestampSec.store(0.0);

    std::promise<std::string> initPromise;
    auto initFuture = initPromise.get_future();

    _worker = std::thread(&VideoRecorder::encoderThreadMain, this, &initPromise);

    const std::string initErr = initFuture.get();
    if (!initErr.empty()) {
        if (_worker.joinable()) {
            _worker.join();
        }
        if (outError) *outError = initErr;
        return false;
    }

    _recording.store(true);
    return true;
}

void VideoRecorder::submitFrameBgra(std::vector<uint8_t>&& bgraPixels, double timestampSeconds) {
    if (!_recording.load()) {
        return;
    }
    const size_t expected = static_cast<size_t>(_width) * static_cast<size_t>(_height) * 4;
    if (bgraPixels.size() < expected) {
        return;
    }

    const int64_t pts100ns = static_cast<int64_t>(std::max(0.0, timestampSeconds) * 10000000.0);
    _lastTimestampSec.store(timestampSeconds);

    {
        std::lock_guard<std::mutex> lock(_queueMutex);
        if (_queue.size() >= kMaxQueuedFrames) {
            // Drop oldest frame if encoder temporarily falls behind
            _queue.pop();
        }
        _queue.push(FramePacket{std::move(bgraPixels), pts100ns});
    }
    _queueCv.notify_one();
}

void VideoRecorder::stop() {
    if (!_recording.exchange(false) && !_worker.joinable()) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(_queueMutex);
        _stopRequested.store(true);
    }
    _queueCv.notify_all();
    if (_worker.joinable()) {
        _worker.join();
    }
    std::lock_guard<std::mutex> lock(_queueMutex);
    while (!_queue.empty()) {
        _queue.pop();
    }
}

void VideoRecorder::encoderThreadMain(std::promise<std::string>* initPromise) {
    const HRESULT hrCom = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool comInit = SUCCEEDED(hrCom);

    HRESULT hr = MFStartup(MF_VERSION);
    if (FAILED(hr)) {
        initPromise->set_value("MFStartup failed: " + hrToString(hr));
        if (comInit) CoUninitialize();
        return;
    }

    ComPtr<IMFAttributes> attrs;
    hr = MFCreateAttributes(&attrs, 2);
    if (SUCCEEDED(hr)) {
        attrs->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
        attrs->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE);
    }

    ComPtr<IMFSinkWriter> sinkWriter;
    hr = MFCreateSinkWriterFromURL(_outputPath.wstring().c_str(), nullptr, attrs.Get(), &sinkWriter);
    if (FAILED(hr)) {
        initPromise->set_value("MFCreateSinkWriterFromURL failed: " + hrToString(hr));
        MFShutdown();
        if (comInit) CoUninitialize();
        return;
    }

    // Configure H.264 output media type
    ComPtr<IMFMediaType> outType;
    hr = MFCreateMediaType(&outType);
    if (SUCCEEDED(hr)) hr = outType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    if (SUCCEEDED(hr)) hr = outType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
    if (SUCCEEDED(hr)) hr = outType->SetUINT32(MF_MT_AVG_BITRATE, 8000000);
    if (SUCCEEDED(hr)) hr = outType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    if (SUCCEEDED(hr)) hr = MFSetAttributeSize(outType.Get(), MF_MT_FRAME_SIZE, static_cast<UINT32>(_width), static_cast<UINT32>(_height));
    if (SUCCEEDED(hr)) hr = MFSetAttributeRatio(outType.Get(), MF_MT_FRAME_RATE, static_cast<UINT32>(_fps), 1);
    if (SUCCEEDED(hr)) hr = MFSetAttributeRatio(outType.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);

    DWORD streamIndex = 0;
    if (SUCCEEDED(hr)) hr = sinkWriter->AddStream(outType.Get(), &streamIndex);

    // Configure RGB32 (BGRA) input media type
    ComPtr<IMFMediaType> inType;
    if (SUCCEEDED(hr)) hr = MFCreateMediaType(&inType);
    if (SUCCEEDED(hr)) hr = inType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    if (SUCCEEDED(hr)) hr = inType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    if (SUCCEEDED(hr)) hr = inType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    if (SUCCEEDED(hr)) hr = MFSetAttributeSize(inType.Get(), MF_MT_FRAME_SIZE, static_cast<UINT32>(_width), static_cast<UINT32>(_height));
    if (SUCCEEDED(hr)) hr = MFSetAttributeRatio(inType.Get(), MF_MT_FRAME_RATE, static_cast<UINT32>(_fps), 1);
    if (SUCCEEDED(hr)) hr = MFSetAttributeRatio(inType.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);

    if (SUCCEEDED(hr)) hr = sinkWriter->SetInputMediaType(streamIndex, inType.Get(), nullptr);
    if (SUCCEEDED(hr)) hr = sinkWriter->BeginWriting();

    if (FAILED(hr)) {
        initPromise->set_value("Media Foundation H.264 init failed: " + hrToString(hr));
        sinkWriter.Reset();
        MFShutdown();
        if (comInit) CoUninitialize();
        return;
    }

    initPromise->set_value("");

    const DWORD rowBytes = static_cast<DWORD>(_width) * 4;
    const DWORD frameBytes = rowBytes * static_cast<DWORD>(_height);
    const int64_t frameDuration = 10000000LL / static_cast<int64_t>(_fps);
    int64_t lastPts = -1;

    while (true) {
        FramePacket pkt;
        {
            std::unique_lock<std::mutex> lock(_queueMutex);
            _queueCv.wait(lock, [this]() { return _stopRequested.load() || !_queue.empty(); });
            if (_queue.empty()) {
                if (_stopRequested.load()) break;
                continue;
            }
            pkt = std::move(_queue.front());
            _queue.pop();
        }

        // Ensure strictly monotonic timestamps for H.264 encoder
        if (pkt.pts100ns <= lastPts) {
            pkt.pts100ns = lastPts + frameDuration;
        }
        lastPts = pkt.pts100ns;

        ComPtr<IMFMediaBuffer> mfBuf;
        if (FAILED(MFCreateMemoryBuffer(frameBytes, &mfBuf))) continue;

        BYTE* dst = nullptr;
        if (SUCCEEDED(mfBuf->Lock(&dst, nullptr, nullptr))) {
            // MFVideoFormat_RGB32 expects bottom-up rows, matching OpenGL glReadPixels directly
            std::memcpy(dst, pkt.bgra.data(), frameBytes);
            mfBuf->Unlock();
            mfBuf->SetCurrentLength(frameBytes);

            ComPtr<IMFSample> sample;
            if (SUCCEEDED(MFCreateSample(&sample))) {
                sample->AddBuffer(mfBuf.Get());
                sample->SetSampleTime(pkt.pts100ns);
                sample->SetSampleDuration(frameDuration);
                if (SUCCEEDED(sinkWriter->WriteSample(streamIndex, sample.Get()))) {
                    ++_encodedFrames;
                }
            }
        }
    }

    sinkWriter->Finalize();
    sinkWriter.Reset();
    MFShutdown();
    if (comInit) {
        CoUninitialize();
    }
}
