#pragma once

#include "common/types.h"
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace qs {

struct GifStats {
    bool success = false;
    int width = 0;
    int height = 0;
    int frameCount = 0;
    int rawFrames = 0;
    uint64_t totalDurationMs = 0;
    uint64_t fileSizeBytes = 0;
    std::wstring outputPath;
    std::wstring errorMsg;
};

// Fast bilinear/area resize for BGRA images.
void ResizeBGRA(const ImageBGRA& src, int dstW, int dstH, ImageBGRA& dst);

// Streaming GIF89a encoder with:
// - Duplicate/static frame duration merging
// - Dirty-rectangle sub-frame cropping with transparent unchanged pixels
// - Median-Cut 255-color adaptive palette + RGB555 lookup table
// - Optional 4x4 Bayer ordered dithering (High quality mode)
// - Flat hash-table LZW encoder (zero per-frame heap allocations)
class GifEncoder {
public:
    GifEncoder();
    ~GifEncoder();

    bool Begin(const std::wstring& outputPath, int width, int height, int quality = 1);
    bool AddFrame(const ImageBGRA& frame, int delayMs);
    GifStats Finish();
    void Abort();

private:
    struct RGB { uint8_t r, g, b; };

    bool FlushPendingFrame();
    void BuildPalette(const ImageBGRA& frame, const RectI& region, RGB outPalette[256], std::vector<int16_t>& outLut);
    double MeasurePaletteError(const ImageBGRA& frame, const RectI& region, const RGB palette[256], std::vector<int16_t>& lut) const;
    int NearestColorIndex(uint8_t r, uint8_t g, uint8_t b, const RGB palette[256], std::vector<int16_t>& lut) const;
    void WriteGifHeaderWithGct();
    void WriteBytes(const void* data, size_t len);
    void WriteU16(uint16_t v);
    void WriteLzwSubBlocks(const std::vector<uint8_t>& indices, int minCodeSize);

    HANDLE file_ = INVALID_HANDLE_VALUE;
    std::wstring outputPath_;
    int width_ = 0;
    int height_ = 0;
    int quality_ = 1;
    bool active_ = false;
    bool headerWritten_ = false;
    bool hasPending_ = false;
    bool hasWrittenFirst_ = false;
    int pendingDelayMs_ = 0;
    int frameCount_ = 0;
    int rawFrames_ = 0;
    uint64_t totalDurationMs_ = 0;

    ImageBGRA pendingFrame_;
    ImageBGRA lastWrittenFrame_;
    RGB globalPalette_[256]{};
    RGB localPalette_[256]{};
    std::vector<int16_t> globalLut_; // 32768 entries (RGB555 -> palette index 0..254)
    std::vector<int16_t> localLut_;
    std::vector<uint8_t> indexedBuf_;

    // Reusable LZW hash table
    std::vector<int32_t> lzwKeys_;
    std::vector<int16_t> lzwCodes_;
};

// Multi-threaded screen recorder session (capture thread + encoder worker thread).
class GifRecorderSession {
public:
    GifRecorderSession();
    ~GifRecorderSession();

    bool Start(const RectI& captureRect, const std::wstring& outputPath, const AppConfig& cfg);
    void Pause();
    void Resume();
    bool IsPaused() const noexcept { return paused_.load(); }
    bool IsRunning() const noexcept { return running_.load(); }
    bool IsAutoStopped() const noexcept { return autoStopped_.load(); }
    bool IsUsingDxgi() const noexcept { return usingDxgi_.load(); }

    uint64_t ElapsedMs() const noexcept { return elapsedMs_.load(); }
    int CapturedFrames() const noexcept { return capturedFrames_.load(); }

    GifStats StopAndWait();
    void Cancel();

private:
    struct QueuedFrame {
        ImageBGRA img;
        int delayMs = 66;
    };

    void CaptureLoop(RectI rect, AppConfig cfg, std::wstring outputPath);
    void EncodeLoop(int outW, int outH, int quality, std::wstring outputPath);

    std::atomic<bool> running_{ false };
    std::atomic<bool> stopRequested_{ false };
    std::atomic<bool> cancelRequested_{ false };
    std::atomic<bool> autoStopped_{ false };
    std::atomic<bool> paused_{ false };
    std::atomic<bool> usingDxgi_{ false };
    std::atomic<uint64_t> elapsedMs_{ 0 };
    std::atomic<int> capturedFrames_{ 0 };

    std::mutex queueMutex_;
    std::condition_variable queueCv_;
    std::deque<QueuedFrame> queue_;
    bool captureDone_ = false;
    bool encoderInitOk_ = false;
    GifStats finalStats_;

    std::thread captureThread_;
    std::thread encodeThread_;
};

} // namespace qs
