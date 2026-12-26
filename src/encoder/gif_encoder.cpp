#include "encoder/gif_encoder.h"
#include "capture/screen_capture.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>
#include <numeric>

namespace qs {

namespace {

constexpr uint8_t kTransparentIdx = 255;
constexpr int kMaxPaletteColors = 255;
constexpr int kLzwHashSize = 16384; // power of 2
constexpr int kLzwHashMask = kLzwHashSize - 1;

constexpr int kBayer4x4[4][4] = {
    {  0,  8,  2, 10 },
    { 12,  4, 14,  6 },
    {  3, 11,  1,  9 },
    { 15,  7, 13,  5 }
};

struct ColorBox {
    size_t start = 0;
    size_t end = 0;
    int rRange = 0;
    int gRange = 0;
    int bRange = 0;

    int maxRange() const {
        return std::max({ rRange, gRange, bRange });
    }
};

struct SampleRGB {
    uint8_t r, g, b;
};

void ComputeBoxRanges(const std::vector<SampleRGB>& samples, ColorBox& box) {
    if (box.start >= box.end) {
        box.rRange = box.gRange = box.bRange = 0;
        return;
    }
    int rMin = 255, rMax = 0, gMin = 255, gMax = 0, bMin = 255, bMax = 0;
    for (size_t i = box.start; i < box.end; ++i) {
        const auto& s = samples[i];
        rMin = std::min(rMin, static_cast<int>(s.r));
        rMax = std::max(rMax, static_cast<int>(s.r));
        gMin = std::min(gMin, static_cast<int>(s.g));
        gMax = std::max(gMax, static_cast<int>(s.g));
        bMin = std::min(bMin, static_cast<int>(s.b));
        bMax = std::max(bMax, static_cast<int>(s.b));
    }
    box.rRange = rMax - rMin;
    box.gRange = gMax - gMin;
    box.bRange = bMax - bMin;
}

class BitWriter {
public:
    BitWriter(std::vector<uint8_t>& outSub) : out_(outSub) {}

    void WriteBits(uint32_t code, int numBits) {
        bitBuf_ |= (code << bitCount_);
        bitCount_ += numBits;
        while (bitCount_ >= 8) {
            block_[blockLen_++] = static_cast<uint8_t>(bitBuf_ & 0xFF);
            bitBuf_ >>= 8;
            bitCount_ -= 8;
            if (blockLen_ == 255) FlushBlock();
        }
    }

    void Finish() {
        if (bitCount_ > 0) {
            block_[blockLen_++] = static_cast<uint8_t>(bitBuf_ & 0xFF);
            bitBuf_ = 0;
            bitCount_ = 0;
        }
        FlushBlock();
        out_.push_back(0); // block terminator
    }

private:
    void FlushBlock() {
        if (blockLen_ == 0) return;
        out_.push_back(static_cast<uint8_t>(blockLen_));
        out_.insert(out_.end(), block_, block_ + blockLen_);
        blockLen_ = 0;
    }

    std::vector<uint8_t>& out_;
    uint32_t bitBuf_ = 0;
    int bitCount_ = 0;
    uint8_t block_[255]{};
    int blockLen_ = 0;
};

inline bool PixelsDifferent(const uint8_t* a, const uint8_t* b, int tol) {
    if (tol == 0) {
        return a[0] != b[0] || a[1] != b[1] || a[2] != b[2];
    }
    return std::abs(static_cast<int>(a[0]) - static_cast<int>(b[0])) > tol ||
           std::abs(static_cast<int>(a[1]) - static_cast<int>(b[1])) > tol ||
           std::abs(static_cast<int>(a[2]) - static_cast<int>(b[2])) > tol;
}

RectI ComputeDirtyRect(const ImageBGRA& prev, const ImageBGRA& curr, int tolerance) {
    if (prev.empty() || prev.width != curr.width || prev.height != curr.height) {
        return { 0, 0, curr.width, curr.height };
    }
    const int w = curr.width;
    const int h = curr.height;
    int minX = w, minY = h, maxX = -1, maxY = -1;

    for (int y = 0; y < h; ++y) {
        const uint8_t* rp = prev.pixels.data() + static_cast<size_t>(y) * w * 4;
        const uint8_t* rc = curr.pixels.data() + static_cast<size_t>(y) * w * 4;
        if (tolerance == 0 && std::memcmp(rp, rc, static_cast<size_t>(w) * 4) == 0) {
            continue;
        }
        for (int x = 0; x < w; ++x) {
            if (PixelsDifferent(rp + x * 4, rc + x * 4, tolerance)) {
                if (x < minX) minX = x;
                if (x > maxX) maxX = x;
                if (y < minY) minY = y;
                if (y > maxY) maxY = y;
            }
        }
    }

    if (maxX < minX || maxY < minY) {
        return { 0, 0, 0, 0 }; // Identical
    }
    return { minX, minY, maxX - minX + 1, maxY - minY + 1 };
}

} // namespace

void ResizeBGRA(const ImageBGRA& src, int dstW, int dstH, ImageBGRA& dst) {
    if (src.empty() || dstW <= 0 || dstH <= 0) return;
    if (src.width == dstW && src.height == dstH) {
        dst = src;
        return;
    }
    dst.resize(dstW, dstH);
    const float xScale = static_cast<float>(src.width) / dstW;
    const float yScale = static_cast<float>(src.height) / dstH;

    for (int y = 0; y < dstH; ++y) {
        float sy = (y + 0.5f) * yScale - 0.5f;
        int y0 = std::clamp(static_cast<int>(std::floor(sy)), 0, src.height - 1);
        int y1 = std::min(y0 + 1, src.height - 1);
        float fy = std::clamp(sy - y0, 0.0f, 1.0f);

        uint8_t* dstRow = dst.pixels.data() + static_cast<size_t>(y) * dstW * 4;
        const uint8_t* srcRow0 = src.pixels.data() + static_cast<size_t>(y0) * src.width * 4;
        const uint8_t* srcRow1 = src.pixels.data() + static_cast<size_t>(y1) * src.width * 4;

        for (int x = 0; x < dstW; ++x) {
            float sx = (x + 0.5f) * xScale - 0.5f;
            int x0 = std::clamp(static_cast<int>(std::floor(sx)), 0, src.width - 1);
            int x1 = std::min(x0 + 1, src.width - 1);
            float fx = std::clamp(sx - x0, 0.0f, 1.0f);

            const uint8_t* p00 = srcRow0 + x0 * 4;
            const uint8_t* p10 = srcRow0 + x1 * 4;
            const uint8_t* p01 = srcRow1 + x0 * 4;
            const uint8_t* p11 = srcRow1 + x1 * 4;

            for (int c = 0; c < 3; ++c) {
                float top = p00[c] + (p10[c] - p00[c]) * fx;
                float bot = p01[c] + (p11[c] - p01[c]) * fx;
                dstRow[x * 4 + c] = static_cast<uint8_t>(std::clamp(top + (bot - top) * fy + 0.5f, 0.0f, 255.0f));
            }
            dstRow[x * 4 + 3] = 255;
        }
    }
}

GifEncoder::GifEncoder() {
    globalLut_.assign(32768, -1);
    localLut_.assign(32768, -1);
    lzwKeys_.assign(kLzwHashSize, -1);
    lzwCodes_.assign(kLzwHashSize, 0);
}

GifEncoder::~GifEncoder() {
    Abort();
}

void GifEncoder::WriteBytes(const void* data, size_t len) {
    if (file_ == INVALID_HANDLE_VALUE || !data || len == 0) return;
    const uint8_t* ptr = static_cast<const uint8_t*>(data);
    while (len > 0) {
        DWORD chunk = static_cast<DWORD>(std::min<size_t>(len, 1 << 20));
        DWORD written = 0;
        if (!WriteFile(file_, ptr, chunk, &written, nullptr) || written == 0) break;
        ptr += written;
        len -= written;
    }
}

void GifEncoder::WriteU16(uint16_t v) {
    uint8_t b[2] = { static_cast<uint8_t>(v & 0xFF), static_cast<uint8_t>((v >> 8) & 0xFF) };
    WriteBytes(b, 2);
}

bool GifEncoder::Begin(const std::wstring& outputPath, int width, int height, int quality) {
    Abort();
    if (width <= 0 || height <= 0 || width > 65535 || height > 65535) return false;

    size_t slash = outputPath.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        EnsureDirectory(outputPath.substr(0, slash));
    }

    file_ = CreateFileW(outputPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                        CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file_ == INVALID_HANDLE_VALUE) return false;

    outputPath_ = outputPath;
    width_ = width;
    height_ = height;
    quality_ = std::clamp(quality, 0, 2);
    active_ = true;
    headerWritten_ = false;
    hasPending_ = false;
    hasWrittenFirst_ = false;
    pendingDelayMs_ = 0;
    frameCount_ = 0;
    rawFrames_ = 0;
    totalDurationMs_ = 0;
    return true;
}

void GifEncoder::WriteGifHeaderWithGct() {
    if (headerWritten_) return;
    WriteBytes("GIF89a", 6);
    WriteU16(static_cast<uint16_t>(width_));
    WriteU16(static_cast<uint16_t>(height_));
    uint8_t packed = 0xF7; // GCT flag=1, color res=7 (8 bits), sort=0, size=7 (256 colors)
    WriteBytes(&packed, 1);
    uint8_t bgAndAspect[2] = { 0, 0 };
    WriteBytes(bgAndAspect, 2);

    uint8_t ct[256 * 3];
    for (int i = 0; i < 256; ++i) {
        ct[i * 3 + 0] = globalPalette_[i].r;
        ct[i * 3 + 1] = globalPalette_[i].g;
        ct[i * 3 + 2] = globalPalette_[i].b;
    }
    WriteBytes(ct, sizeof(ct));

    const uint8_t netscape[] = {
        0x21, 0xFF, 0x0B,
        'N','E','T','S','C','A','P','E','2','.','0',
        0x03, 0x01, 0x00, 0x00, 0x00
    };
    WriteBytes(netscape, sizeof(netscape));
    headerWritten_ = true;
}

void GifEncoder::BuildPalette(const ImageBGRA& frame, const RectI& region, RGB outPalette[256], std::vector<int16_t>& outLut) {
    const int step = std::max(1, static_cast<int>(std::sqrt(static_cast<double>(region.w) * region.h / 16384.0)));
    std::vector<SampleRGB> samples;
    samples.reserve(static_cast<size_t>((region.w / step + 1) * (region.h / step + 1)));

    for (int y = region.y; y < region.bottom(); y += step) {
        const uint8_t* row = frame.pixels.data() + static_cast<size_t>(y) * frame.stride();
        for (int x = region.x; x < region.right(); x += step) {
            const uint8_t* px = row + static_cast<size_t>(x) * 4;
            samples.push_back({ px[2], px[1], px[0] });
        }
    }

    if (samples.empty()) {
        for (int i = 0; i < 256; ++i) {
            outPalette[i] = { static_cast<uint8_t>(i), static_cast<uint8_t>(i), static_cast<uint8_t>(i) };
        }
        std::fill(outLut.begin(), outLut.end(), static_cast<int16_t>(-1));
        return;
    }

    std::vector<ColorBox> boxes;
    boxes.reserve(kMaxPaletteColors);
    ColorBox initial{ 0, samples.size(), 0, 0, 0 };
    ComputeBoxRanges(samples, initial);
    boxes.push_back(initial);

    while (static_cast<int>(boxes.size()) < kMaxPaletteColors) {
        size_t bestIdx = 0;
        double bestScore = -1.0;
        for (size_t i = 0; i < boxes.size(); ++i) {
            size_t count = boxes[i].end - boxes[i].start;
            if (count <= 1) continue;
            int range = boxes[i].maxRange();
            if (range == 0) continue;
            double score = range * std::sqrt(static_cast<double>(count));
            if (score > bestScore) {
                bestScore = score;
                bestIdx = i;
            }
        }
        if (bestScore <= 0.0) break;

        ColorBox box = boxes[bestIdx];
        int channel = (box.rRange >= box.gRange && box.rRange >= box.bRange) ? 0
                    : (box.gRange >= box.bRange) ? 1 : 2;
        size_t mid = box.start + (box.end - box.start) / 2;

        std::nth_element(samples.begin() + box.start, samples.begin() + mid, samples.begin() + box.end,
            [channel](const SampleRGB& a, const SampleRGB& b) {
                if (channel == 0) return a.r < b.r;
                if (channel == 1) return a.g < b.g;
                return a.b < b.b;
            });

        ColorBox left{ box.start, mid, 0, 0, 0 };
        ColorBox right{ mid, box.end, 0, 0, 0 };
        ComputeBoxRanges(samples, left);
        ComputeBoxRanges(samples, right);
        boxes[bestIdx] = left;
        boxes.push_back(right);
    }

    int idx = 0;
    for (const auto& b : boxes) {
        if (idx >= kMaxPaletteColors) break;
        if (b.start >= b.end) continue;
        uint64_t sr = 0, sg = 0, sb = 0;
        for (size_t i = b.start; i < b.end; ++i) {
            sr += samples[i].r;
            sg += samples[i].g;
            sb += samples[i].b;
        }
        uint64_t n = b.end - b.start;
        outPalette[idx++] = {
            static_cast<uint8_t>((sr + n / 2) / n),
            static_cast<uint8_t>((sg + n / 2) / n),
            static_cast<uint8_t>((sb + n / 2) / n)
        };
    }
    while (idx < 256) {
        outPalette[idx++] = { 0, 0, 0 };
    }
    std::fill(outLut.begin(), outLut.end(), static_cast<int16_t>(-1));
}

int GifEncoder::NearestColorIndex(uint8_t r, uint8_t g, uint8_t b, const RGB palette[256], std::vector<int16_t>& lut) const {
    int key = ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3);
    int16_t cached = lut[key];
    if (cached >= 0) return cached;

    int bestIdx = 0;
    int bestDist = std::numeric_limits<int>::max();
    for (int i = 0; i < kMaxPaletteColors; ++i) {
        int dr = static_cast<int>(r) - palette[i].r;
        int dg = static_cast<int>(g) - palette[i].g;
        int db = static_cast<int>(b) - palette[i].b;
        int dist = dr * dr * 3 + dg * dg * 4 + db * db * 2;
        if (dist < bestDist) {
            bestDist = dist;
            bestIdx = i;
            if (dist == 0) break;
        }
    }
    lut[key] = static_cast<int16_t>(bestIdx);
    return bestIdx;
}

double GifEncoder::MeasurePaletteError(const ImageBGRA& frame, const RectI& region, const RGB palette[256], std::vector<int16_t>& lut) const {
    int step = std::max(2, static_cast<int>(std::sqrt(static_cast<double>(region.w) * region.h / 1024.0)));
    uint64_t totalErr = 0;
    uint64_t count = 0;
    for (int y = region.y; y < region.bottom(); y += step) {
        const uint8_t* row = frame.pixels.data() + static_cast<size_t>(y) * frame.stride();
        for (int x = region.x; x < region.right(); x += step) {
            const uint8_t* px = row + static_cast<size_t>(x) * 4;
            int idx = NearestColorIndex(px[2], px[1], px[0], palette, lut);
            int dr = std::abs(static_cast<int>(px[2]) - palette[idx].r);
            int dg = std::abs(static_cast<int>(px[1]) - palette[idx].g);
            int db = std::abs(static_cast<int>(px[0]) - palette[idx].b);
            totalErr += static_cast<uint64_t>(dr + dg + db);
            ++count;
        }
    }
    return count > 0 ? static_cast<double>(totalErr) / (count * 3.0) : 0.0;
}

void GifEncoder::WriteLzwSubBlocks(const std::vector<uint8_t>& indices, int minCodeSize) {
    uint8_t mcs = static_cast<uint8_t>(minCodeSize);
    WriteBytes(&mcs, 1);

    std::vector<uint8_t> subBlocks;
    subBlocks.reserve(indices.size() / 2 + 64);
    BitWriter bw(subBlocks);

    const int clearCode = 1 << minCodeSize;
    const int eoiCode = clearCode + 1;
    int codeSize = minCodeSize + 1;
    int nextCode = eoiCode + 1;

    std::fill(lzwKeys_.begin(), lzwKeys_.end(), -1);
    bw.WriteBits(clearCode, codeSize);

    if (indices.empty()) {
        bw.WriteBits(eoiCode, codeSize);
        bw.Finish();
        WriteBytes(subBlocks.data(), subBlocks.size());
        return;
    }

    int prefix = indices[0];
    for (size_t i = 1; i < indices.size(); ++i) {
        int k = indices[i];
        int key = (prefix << 8) | k;

        // Open-addressing hash lookup
        int slot = ((key * 2654435761u) >> 18) & kLzwHashMask;
        int foundCode = -1;
        while (lzwKeys_[slot] != -1) {
            if (lzwKeys_[slot] == key) {
                foundCode = lzwCodes_[slot];
                break;
            }
            slot = (slot + 1) & kLzwHashMask;
        }

        if (foundCode != -1) {
            prefix = foundCode;
        } else {
            bw.WriteBits(static_cast<uint32_t>(prefix), codeSize);
            if (nextCode < 4096) {
                lzwKeys_[slot] = key;
                lzwCodes_[slot] = static_cast<int16_t>(nextCode);
                if (nextCode == (1 << codeSize) && codeSize < 12) {
                    ++codeSize;
                }
                ++nextCode;
            } else {
                bw.WriteBits(static_cast<uint32_t>(clearCode), codeSize);
                std::fill(lzwKeys_.begin(), lzwKeys_.end(), -1);
                codeSize = minCodeSize + 1;
                nextCode = eoiCode + 1;
            }
            prefix = k;
        }
    }

    bw.WriteBits(static_cast<uint32_t>(prefix), codeSize);
    bw.WriteBits(static_cast<uint32_t>(eoiCode), codeSize);
    bw.Finish();
    WriteBytes(subBlocks.data(), subBlocks.size());
}

bool GifEncoder::FlushPendingFrame() {
    if (!active_ || !hasPending_) return true;

    const int tolerance = (quality_ == 0) ? 4 : 0;
    RectI dirty = hasWrittenFirst_
        ? ComputeDirtyRect(lastWrittenFrame_, pendingFrame_, tolerance)
        : RectI{ 0, 0, width_, height_ };

    if (dirty.empty() && hasWrittenFirst_) {
        hasPending_ = false;
        return true;
    }

    bool useTransparency = hasWrittenFirst_;
    bool writeLocalPalette = false;
    const RGB* activePalette = globalPalette_;
    std::vector<int16_t>* activeLut = &globalLut_;

    if (!headerWritten_) {
        BuildPalette(pendingFrame_, dirty, globalPalette_, globalLut_);
        WriteGifHeaderWithGct();
        writeLocalPalette = false; // Frame 0 uses the Global Color Table
    } else {
        double threshold = (quality_ == 2) ? 8.0 : (quality_ == 1) ? 14.0 : 24.0;
        if (MeasurePaletteError(pendingFrame_, dirty, globalPalette_, globalLut_) > threshold) {
            BuildPalette(pendingFrame_, dirty, localPalette_, localLut_);
            writeLocalPalette = true;
            activePalette = localPalette_;
            activeLut = &localLut_;
        }
    }

    // Graphic Control Extension (delay in 1/100s units)
    uint16_t delayCs = static_cast<uint16_t>(std::clamp((pendingDelayMs_ + 5) / 10, 1, 65535));
    uint8_t gceFlags = static_cast<uint8_t>((1 << 2) | (useTransparency ? 0x01 : 0x00)); // disposal=1 (do not dispose)
    uint8_t gce[8] = {
        0x21, 0xF9, 0x04,
        gceFlags,
        static_cast<uint8_t>(delayCs & 0xFF),
        static_cast<uint8_t>((delayCs >> 8) & 0xFF),
        kTransparentIdx,
        0x00
    };
    WriteBytes(gce, sizeof(gce));

    // Image Descriptor
    uint8_t imgSep = 0x2C;
    WriteBytes(&imgSep, 1);
    WriteU16(static_cast<uint16_t>(dirty.x));
    WriteU16(static_cast<uint16_t>(dirty.y));
    WriteU16(static_cast<uint16_t>(dirty.w));
    WriteU16(static_cast<uint16_t>(dirty.h));
    uint8_t imgPacked = writeLocalPalette ? 0x87 : 0x00; // LCT flag + size=7 (256 colors)
    WriteBytes(&imgPacked, 1);

    if (writeLocalPalette) {
        uint8_t ct[256 * 3];
        for (int i = 0; i < 256; ++i) {
            ct[i * 3 + 0] = localPalette_[i].r;
            ct[i * 3 + 1] = localPalette_[i].g;
            ct[i * 3 + 2] = localPalette_[i].b;
        }
        WriteBytes(ct, sizeof(ct));
    }

    // Build indexed pixel array for dirty rect
    indexedBuf_.resize(static_cast<size_t>(dirty.w) * dirty.h);
    const bool dither = (quality_ == 2);
    size_t outIdx = 0;
    for (int y = dirty.y; y < dirty.bottom(); ++y) {
        const uint8_t* currRow = pendingFrame_.pixels.data() + static_cast<size_t>(y) * pendingFrame_.stride();
        const uint8_t* prevRow = hasWrittenFirst_
            ? (lastWrittenFrame_.pixels.data() + static_cast<size_t>(y) * lastWrittenFrame_.stride())
            : nullptr;

        for (int x = dirty.x; x < dirty.right(); ++x) {
            const uint8_t* cp = currRow + static_cast<size_t>(x) * 4;
            if (useTransparency && prevRow && !PixelsDifferent(prevRow + static_cast<size_t>(x) * 4, cp, tolerance)) {
                indexedBuf_[outIdx++] = kTransparentIdx;
            } else {
                int r = cp[2], g = cp[1], b = cp[0];
                if (dither) {
                    int bias = (kBayer4x4[y & 3][x & 3] - 8);
                    r = std::clamp(r + bias, 0, 255);
                    g = std::clamp(g + bias, 0, 255);
                    b = std::clamp(b + bias, 0, 255);
                }
                indexedBuf_[outIdx++] = static_cast<uint8_t>(
                    NearestColorIndex(static_cast<uint8_t>(r), static_cast<uint8_t>(g), static_cast<uint8_t>(b),
                                      activePalette, *activeLut)
                );
            }
        }
    }

    WriteLzwSubBlocks(indexedBuf_, 8);

    lastWrittenFrame_ = pendingFrame_;
    hasWrittenFirst_ = true;
    hasPending_ = false;
    ++frameCount_;
    totalDurationMs_ += static_cast<uint64_t>(delayCs) * 10;
    return true;
}

bool GifEncoder::AddFrame(const ImageBGRA& frame, int delayMs) {
    if (!active_ || frame.empty() || frame.width != width_ || frame.height != height_) return false;
    delayMs = std::max(10, delayMs);
    ++rawFrames_;

    const int tolerance = (quality_ == 0) ? 4 : 0;
    if (hasPending_) {
        RectI diff = ComputeDirtyRect(pendingFrame_, frame, tolerance);
        if (diff.empty() && pendingDelayMs_ + delayMs <= 60000) {
            // Merge static frame duration!
            pendingDelayMs_ += delayMs;
            return true;
        }
        if (!FlushPendingFrame()) return false;
    }

    pendingFrame_ = frame;
    pendingDelayMs_ = delayMs;
    hasPending_ = true;
    return true;
}

GifStats GifEncoder::Finish() {
    GifStats stats;
    stats.outputPath = outputPath_;
    stats.width = width_;
    stats.height = height_;
    if (!active_) {
        stats.errorMsg = L"编码器未启动";
        return stats;
    }

    FlushPendingFrame();
    uint8_t trailer = 0x3B;
    WriteBytes(&trailer, 1);

    LARGE_INTEGER fsize{};
    GetFileSizeEx(file_, &fsize);
    CloseHandle(file_);
    file_ = INVALID_HANDLE_VALUE;
    active_ = false;

    stats.success = (frameCount_ > 0);
    stats.frameCount = frameCount_;
    stats.rawFrames = rawFrames_;
    stats.totalDurationMs = totalDurationMs_;
    stats.fileSizeBytes = static_cast<uint64_t>(std::max<LONGLONG>(0, fsize.QuadPart));
    if (!stats.success) stats.errorMsg = L"没有可编码的画面帧";
    return stats;
}

void GifEncoder::Abort() {
    if (file_ != INVALID_HANDLE_VALUE) {
        CloseHandle(file_);
        file_ = INVALID_HANDLE_VALUE;
    }
    active_ = false;
    hasPending_ = false;
}

// =============================================================================
// GifRecorderSession
// =============================================================================

GifRecorderSession::GifRecorderSession() = default;
GifRecorderSession::~GifRecorderSession() {
    Cancel();
}

bool GifRecorderSession::Start(const RectI& captureRect, const std::wstring& outputPath, const AppConfig& cfg) {
    if (running_.load()) return false;
    RectI r = captureRect.normalized();
    if (r.empty()) return false;

    int outW = std::max(16, (r.w * cfg.gifScalePercent) / 100);
    int outH = std::max(16, (r.h * cfg.gifScalePercent) / 100);

    stopRequested_.store(false);
    cancelRequested_.store(false);
    autoStopped_.store(false);
    paused_.store(false);
    elapsedMs_.store(0);
    capturedFrames_.store(0);
    captureDone_ = false;
    encoderInitOk_ = false;
    finalStats_ = {};
    {
        std::lock_guard<std::mutex> lock(queueMutex_);
        queue_.clear();
    }

    running_.store(true);
    encodeThread_ = std::thread(&GifRecorderSession::EncodeLoop, this, outW, outH, cfg.gifQuality, outputPath);
    captureThread_ = std::thread(&GifRecorderSession::CaptureLoop, this, r, cfg, outputPath);
    return true;
}

void GifRecorderSession::Pause() { paused_.store(true); }
void GifRecorderSession::Resume() { paused_.store(false); }

void GifRecorderSession::CaptureLoop(RectI rect, AppConfig cfg, std::wstring /*outputPath*/) {
    FastRegionCapturer capturer;
    capturer.Init(rect, true);
    usingDxgi_.store(capturer.IsUsingDxgi());

    const int fps = std::clamp(cfg.gifFps, 5, 30);
    const int frameIntervalMs = std::max(16, 1000 / fps);
    const uint64_t maxDurMs = static_cast<uint64_t>(std::max(5, cfg.gifMaxDurationSec)) * 1000;

    ImageBGRA lastRawFrame;
    ImageBGRA lastComposited;
    bool haveLast = false;
    POINT lastCursorPt{ -99999, -99999 };
    HCURSOR lastCursorHandle = nullptr;
    auto lastTick = std::chrono::steady_clock::now();

    while (!stopRequested_.load() && !cancelRequested_.load()) {
        auto frameStart = std::chrono::steady_clock::now();
        if (paused_.load()) {
            lastTick = frameStart;
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
            continue;
        }

        int dtMs = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(frameStart - lastTick).count());
        if (dtMs < 1) dtMs = frameIntervalMs;
        lastTick = frameStart;

        bool changed = false;
        ImageBGRA frame;
        if (capturer.CaptureFrame(frame, false, changed, static_cast<UINT>(std::min(frameIntervalMs, 35)))) {
            if (changed && !frame.empty()) {
                lastRawFrame = std::move(frame);
                haveLast = true;
            }
            if (haveLast) {
                bool cursorChanged = false;
                if (cfg.captureCursor) {
                    CURSORINFO ci{};
                    ci.cbSize = sizeof(ci);
                    if (GetCursorInfo(&ci)) {
                        if (ci.ptScreenPos.x != lastCursorPt.x ||
                            ci.ptScreenPos.y != lastCursorPt.y ||
                            ci.hCursor != lastCursorHandle) {
                            lastCursorPt = ci.ptScreenPos;
                            lastCursorHandle = ci.hCursor;
                            cursorChanged = true;
                        }
                    }
                }
                if (changed || cursorChanged || lastComposited.empty()) {
                    lastComposited = lastRawFrame;
                    if (cfg.captureCursor) {
                        DrawCursorOntoBGRA(lastComposited, rect.x, rect.y);
                    }
                }
                std::lock_guard<std::mutex> lock(queueMutex_);
                if (queue_.size() < 24) {
                    queue_.push_back({ lastComposited, std::clamp(dtMs, 10, 1000) });
                    capturedFrames_.fetch_add(1);
                } else {
                    // Queue full: merge duration into the tail frame to avoid losing timing.
                    queue_.back().delayMs = std::min(60000, queue_.back().delayMs + dtMs);
                }
                queueCv_.notify_one();
            }
        }

        uint64_t elapsed = elapsedMs_.fetch_add(static_cast<uint64_t>(dtMs)) + dtMs;
        if (elapsed >= maxDurMs) {
            autoStopped_.store(true);
            stopRequested_.store(true);
            break;
        }

        auto spentMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - frameStart).count();
        if (spentMs < frameIntervalMs) {
            std::this_thread::sleep_for(std::chrono::milliseconds(frameIntervalMs - spentMs));
        }
    }

    capturer.Shutdown();
    {
        std::lock_guard<std::mutex> lock(queueMutex_);
        captureDone_ = true;
    }
    queueCv_.notify_one();
}

void GifRecorderSession::EncodeLoop(int outW, int outH, int quality, std::wstring outputPath) {
    GifEncoder encoder;
    encoderInitOk_ = encoder.Begin(outputPath, outW, outH, quality);
    ImageBGRA resized;

    while (true) {
        QueuedFrame qf;
        {
            std::unique_lock<std::mutex> lock(queueMutex_);
            queueCv_.wait(lock, [this] {
                return !queue_.empty() || captureDone_ || cancelRequested_.load();
            });
            if (cancelRequested_.load()) break;
            if (queue_.empty() && captureDone_) break;
            qf = std::move(queue_.front());
            queue_.pop_front();
        }

        if (!encoderInitOk_) continue;
        if (qf.img.width != outW || qf.img.height != outH) {
            ResizeBGRA(qf.img, outW, outH, resized);
            encoder.AddFrame(resized, qf.delayMs);
        } else {
            encoder.AddFrame(qf.img, qf.delayMs);
        }
    }

    if (cancelRequested_.load()) {
        encoder.Abort();
        DeleteFileW(outputPath.c_str());
        finalStats_ = {};
        finalStats_.errorMsg = L"已取消";
    } else if (!encoderInitOk_) {
        finalStats_ = {};
        finalStats_.errorMsg = L"无法创建输出 GIF 文件";
    } else {
        finalStats_ = encoder.Finish();
    }
}

GifStats GifRecorderSession::StopAndWait() {
    if (!running_.load()) return finalStats_;
    stopRequested_.store(true);
    queueCv_.notify_all();
    if (captureThread_.joinable()) captureThread_.join();
    if (encodeThread_.joinable()) encodeThread_.join();
    running_.store(false);
    return finalStats_;
}

void GifRecorderSession::Cancel() {
    if (!running_.load()) return;
    cancelRequested_.store(true);
    stopRequested_.store(true);
    queueCv_.notify_all();
    if (captureThread_.joinable()) captureThread_.join();
    if (encodeThread_.joinable()) encodeThread_.join();
    running_.store(false);
}

} // namespace qs
