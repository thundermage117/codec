#include <cstdint>
#include <cstdlib>
#include <algorithm>
#include <cmath>
#include <emscripten.h>
#include "ImageCodec.h"
#include "CodecAnalysis.h"
#include "Image.h"
#include "colorspace.h"
#include "transform.h"
#include "wavelet.h"
#include "MotionEstimator.h"

// A global session to hold the state between calls from JavaScript.
struct CodecSession {
    Image originalImage;
    Image originalYCrCb;
    Image processedBgr;   // cached so view switches don't re-run colour conversion
    Image processedYCrCb;
    Image inspectionChannel;
    double lastBitEstimate = 0.0;
    double rdBitEstimate = 0.0;
    int quality = 50;
    int csMode = 444;
    int transformMode = 0;
    CodecMetrics metrics;
    bool initialized = false;
    bool useTint = true;
};

static CodecSession g_session;
static double g_artifact_gain = 5.0;

// Motion estimation global state
static MotionEstimator g_me;
static std::vector<MotionVector> g_mvs;
static std::vector<std::pair<int,int>> g_search_steps;

// View modes for get_view_ptr. Mirrors ViewMode in web/src/lib/state.svelte.ts;
// web/tests/unit/wasm-contracts.test.js checks the two agree.
enum ViewMode {
    RGB = 0,
    Artifacts = 1,
    Y = 2,
    Cr = 3,
    Cb = 4,
    EdgeDistortion = 5,
    BlockingMap = 6,
    Subbands = 7
};

static ImageCodec::ChromaSubsampling map_cs_mode(int mode) {
    switch (mode) {
        case 422: return ImageCodec::ChromaSubsampling::CS_422;
        case 420: return ImageCodec::ChromaSubsampling::CS_420;
        case 444:
        default:  return ImageCodec::ChromaSubsampling::CS_444;
    }
}

// `transform_mode` arguments: mirrors Transform in web/src/lib/transforms.ts
// (checked by web/tests/unit/wasm-contracts.test.js).
static ImageCodec::TransformType map_transform_mode(int mode) {
    switch (mode) {
        case 1:  return ImageCodec::TransformType::DWT_HAAR;
        case 2:  return ImageCodec::TransformType::DWT_97;
        default: return ImageCodec::TransformType::DCT;
    }
}

// Copies one channel (0=Y, 1=Cr, 2=Cb) out of an interleaved YCrCb image.
static Image extractChannel(const Image& ycrcb, int offset) {
    Image channel(ycrcb.width(), ycrcb.height(), 1);
    const double* src = ycrcb.data();
    double* dst = channel.data();
    const size_t numPixels = static_cast<size_t>(ycrcb.width()) * ycrcb.height();
    for (size_t i = 0; i < numPixels; ++i) dst[i] = src[i * 3 + offset];
    return channel;
}

// Clamps to [0, 255] and rounds to the nearest level. A bare cast truncates,
// which darkens the displayed image by half a level on average.
static uint8_t toByte(double v) {
    return static_cast<uint8_t>(std::max(0.0, std::min(v, 255.0)) + 0.5);
}

extern "C" {

EMSCRIPTEN_KEEPALIVE
void init_session(uint8_t* rgba_input, int width, int height) {
    if (!rgba_input || width <= 0 || height <= 0) return;

    g_session.originalImage = Image(width, height, 3);
    double* imgData = g_session.originalImage.data();
    const size_t numPixels = static_cast<size_t>(width) * height;

    // Convert RGBA from canvas to BGR for the codec
    for (size_t i = 0; i < numPixels; ++i) {
        imgData[i * 3 + 0] = static_cast<double>(rgba_input[i * 4 + 2]); // B
        imgData[i * 3 + 1] = static_cast<double>(rgba_input[i * 4 + 1]); // G
        imgData[i * 3 + 2] = static_cast<double>(rgba_input[i * 4 + 0]); // R
    }
    g_session.originalYCrCb = bgrToYCrCb(g_session.originalImage);
    g_session.initialized = true;
}

// Encodes the session image and stores the reconstruction (no metrics).
static void encodeIntoSession(int quality, int cs_mode, int transform_mode) {
    ImageCodec codec(quality, true, map_cs_mode(cs_mode), map_transform_mode(transform_mode));
    g_session.processedBgr = codec.process(g_session.originalImage);
    g_session.lastBitEstimate = codec.getLastBitEstimate();
    g_session.processedYCrCb = bgrToYCrCb(g_session.processedBgr);
    g_session.quality = quality;
    g_session.csMode = cs_mode;
    g_session.transformMode = transform_mode;
}

EMSCRIPTEN_KEEPALIVE
void process_image(int quality, int cs_mode, int transform_mode) {
    if (!g_session.initialized) return;

    encodeIntoSession(quality, cs_mode, transform_mode);
    g_session.metrics = CodecAnalysis::computeMetrics(g_session.originalImage, g_session.processedBgr);
}

// Fast path for live preview while a slider is dragged: updates the displayed
// reconstruction and bit estimate but skips PSNR/SSIM (left from the last
// process_image call). Follow up with process_image once the value settles.
EMSCRIPTEN_KEEPALIVE
void preview_image(int quality, int cs_mode, int transform_mode) {
    if (!g_session.initialized) return;
    encodeIntoSession(quality, cs_mode, transform_mode);
}

// Lightweight encode for rate–distortion sweeps: returns luma PSNR and records
// the bit estimate (read via get_rd_bit_estimate) without touching the
// session's processed image or computing SSIM.
EMSCRIPTEN_KEEPALIVE
double rd_encode(int quality, int cs_mode, int transform_mode) {
    if (!g_session.initialized) return 0.0;

    ImageCodec codec(quality, true, map_cs_mode(cs_mode), map_transform_mode(transform_mode));
    Image processedBgr = codec.process(g_session.originalImage);
    g_session.rdBitEstimate = codec.getLastBitEstimate();
    return CodecAnalysis::computePSNR(extractChannel(g_session.originalYCrCb, 0),
                                      extractChannel(bgrToYCrCb(processedBgr), 0));
}

EMSCRIPTEN_KEEPALIVE
double get_rd_bit_estimate() {
    return g_session.initialized ? g_session.rdBitEstimate : 0.0;
}

EMSCRIPTEN_KEEPALIVE
uint8_t* get_view_ptr(int mode) {
    if (!g_session.initialized) return nullptr;

    const int width = g_session.originalImage.width();
    const int height = g_session.originalImage.height();
    const size_t numPixels = static_cast<size_t>(width) * height;
    const size_t totalRgbaValues = numPixels * 4;

    uint8_t* rgba_output = (uint8_t*)malloc(totalRgbaValues);
    if (!rgba_output) return nullptr;

    Image viewImage;

    switch (static_cast<ViewMode>(mode)) {
        case RGB:
            viewImage = g_session.processedBgr;
            break;
        case Artifacts:
            viewImage = CodecAnalysis::computeArtifactMap(
                g_session.originalImage,
                g_session.processedBgr,
                g_artifact_gain
            );
            break;
        case EdgeDistortion:
            viewImage = CodecAnalysis::computeEdgeDistortionMap(g_session.originalImage, g_session.processedBgr);
            break;
        case BlockingMap:
            viewImage = CodecAnalysis::computeBlockingMap(g_session.processedBgr);
            break;
        case Subbands: {
            // Wavelet pyramid of the original luma at the current settings.
            // DCT has no subband pyramid, so fall back to the reconstructed image.
            ImageCodec codec(g_session.quality, true, map_cs_mode(g_session.csMode),
                             map_transform_mode(g_session.transformMode));
            viewImage = codec.isWavelet()
                ? codec.subbandMap(extractChannel(g_session.originalYCrCb, 0))
                : g_session.processedBgr;
            break;
        }
        case Y:
        case Cr:
        case Cb: {
            const int offset = (mode == Y) ? 0 : (mode == Cr ? 1 : 2);
            Image channel = extractChannel(g_session.processedYCrCb, offset);
            const double* channelData = channel.data();

            // Convert grayscale channel to 3-channel BGR for display
            Image bgrChannel(width, height, 3);
            double* bgrData = bgrChannel.data();
            for (size_t i = 0; i < numPixels; ++i) {
                if (mode == Y) {
                    bgrData[i * 3 + 0] = channelData[i]; // B
                    bgrData[i * 3 + 1] = channelData[i]; // G
                    bgrData[i * 3 + 2] = channelData[i]; // R
                } else if (mode == Cr && g_session.useTint) {
                    bgrData[i * 3 + 0] = 128.0;          // B
                    bgrData[i * 3 + 1] = 128.0;          // G
                    bgrData[i * 3 + 2] = channelData[i]; // R (Tinted Red)
                } else if (mode == Cb && g_session.useTint) {
                    bgrData[i * 3 + 0] = channelData[i]; // B (Tinted Blue)
                    bgrData[i * 3 + 1] = 128.0;          // G
                    bgrData[i * 3 + 2] = 128.0;          // R
                } else {
                    // Grayscale for Cr/Cb if tint is disabled
                    bgrData[i * 3 + 0] = channelData[i];
                    bgrData[i * 3 + 1] = channelData[i];
                    bgrData[i * 3 + 2] = channelData[i];
                }
            }
            viewImage = bgrChannel;
            break;
        }
    }

    const double* viewData = viewImage.data();
    const int viewCh = viewImage.channels();
    // Convert viewImage to 4-channel RGBA for the canvas.
    // EdgeDistortion and BlockingMap return 1-channel images; handle both cases.
    for (size_t i = 0; i < numPixels; ++i) {
        if (viewCh == 1) {
            uint8_t v = toByte(viewData[i]);
            rgba_output[i * 4 + 0] = v; // R
            rgba_output[i * 4 + 1] = v; // G
            rgba_output[i * 4 + 2] = v; // B
        } else {
            rgba_output[i * 4 + 0] = toByte(viewData[i * 3 + 2]); // R
            rgba_output[i * 4 + 1] = toByte(viewData[i * 3 + 1]); // G
            rgba_output[i * 4 + 2] = toByte(viewData[i * 3 + 0]); // B
        }
        rgba_output[i * 4 + 3] = 255; // Alpha
    }
    return rgba_output;
}

EMSCRIPTEN_KEEPALIVE
void set_view_tint(int enable) {
    g_session.useTint = (enable != 0);
}

EMSCRIPTEN_KEEPALIVE
void set_artifact_gain(double gain) {
    if (gain > 0.0) g_artifact_gain = gain;
}

EMSCRIPTEN_KEEPALIVE
double get_psnr_y() {
    return g_session.initialized ? g_session.metrics.psnrY : 0.0;
}

EMSCRIPTEN_KEEPALIVE
double get_psnr_cr() {
    return g_session.initialized ? g_session.metrics.psnrCr : 0.0;
}

EMSCRIPTEN_KEEPALIVE
double get_psnr_cb() {
    return g_session.initialized ? g_session.metrics.psnrCb : 0.0;
}

EMSCRIPTEN_KEEPALIVE
double get_ssim_y() {
    return g_session.initialized ? g_session.metrics.ssimY : 0.0;
}

EMSCRIPTEN_KEEPALIVE
double get_ssim_cr() {
    return g_session.initialized ? g_session.metrics.ssimCr : 0.0;
}

EMSCRIPTEN_KEEPALIVE
double get_ssim_cb() {
    return g_session.initialized ? g_session.metrics.ssimCb : 0.0;
}

EMSCRIPTEN_KEEPALIVE
double get_last_bit_estimate() {
    return g_session.initialized ? g_session.lastBitEstimate : 0.0;
}

// Coefficient statistics of the original luma for every transform at the
// given quality, computed with the codec's own transform and quantizer.
// Returns a malloc'd array of 3 × (NUM_BINS + 1) doubles, one record per
// transform mode (0 = DCT, 1 = Haar, 2 = CDF 9/7):
//   [histogram[0..NUM_BINS-1], zeroFraction]
// See ImageCodec::CoefficientStats for the bin layout. Caller must free.
EMSCRIPTEN_KEEPALIVE
double* get_coeff_stats(int quality) {
    if (!g_session.initialized) return nullptr;

    constexpr int BINS = ImageCodec::CoefficientStats::NUM_BINS;
    constexpr int RECORD = BINS + 1;
    double* out = (double*)malloc(3 * RECORD * sizeof(double));
    if (!out) return nullptr;

    const Image luma = extractChannel(g_session.originalYCrCb, 0);
    for (int mode = 0; mode < 3; ++mode) {
        ImageCodec codec(quality, true, ImageCodec::ChromaSubsampling::CS_444, map_transform_mode(mode));
        const auto stats = codec.coefficientStats(luma);
        std::copy(stats.histogram, stats.histogram + BINS, out + mode * RECORD);
        out[mode * RECORD + BINS] = stats.zeroFraction;
    }
    return out;
}

EMSCRIPTEN_KEEPALIVE
double* inspect_block_data(int blockX, int blockY, int channelIndex, int quality, int cs_mode, int transform_mode) {
    if (!g_session.initialized) return nullptr;

    // 1. Extract the specific channel from cached YCrCb (Y=0, Cr=1, Cb=2)
    const int offset = (channelIndex == 0) ? 0 : (channelIndex == 1 ? 1 : 2);
    g_session.inspectionChannel = extractChannel(g_session.originalYCrCb, offset);
    const Image& channel = g_session.inspectionChannel;

    bool isChroma = (channelIndex != 0);
    auto cs = map_cs_mode(cs_mode);
    
    // 2. Handle Chroma Subsampling
    // Pointer to the image we will actually inspect (either full res channel or downsampled)
    const Image* blockSourcePtr = &channel;
    int targetBx = blockX;
    int targetBy = blockY;

    Image downsampled;
    if (isChroma && cs != ImageCodec::ChromaSubsampling::CS_444) {
        downsampled = ImageCodec::downsampleChannel(channel, cs);
        blockSourcePtr = &downsampled;
        
        // Map 8x8 block coords in original space to 8x8 block coords in downsampled space
        // 4:2:0 -> 2x2 original blocks = 1 chroma block
        int scaleX = 2; // 4:2:2 and 4:2:0 both halve width
        int scaleY = (cs == ImageCodec::ChromaSubsampling::CS_420) ? 2 : 1;
        
        targetBx = blockX / scaleX;
        targetBy = blockY / scaleY;
    }

    // 3. Inspect the block
    auto transform = map_transform_mode(transform_mode);
    ImageCodec codec(quality, true, cs, transform);
    static ImageCodec::BlockDebugData debugData;
    debugData = codec.inspectBlock(*blockSourcePtr, targetBx, targetBy, isChroma);

    return (double*)&debugData;
}

// ---------------------------------------------------------------------------
// Motion Estimation bindings
// ---------------------------------------------------------------------------

// Helper: convert RGBA uint8 canvas buffer → 3-channel RGB Image
static Image rgbaToRgbImage(uint8_t* rgba, int w, int h) {
    Image img(w, h, 3);
    const size_t n = static_cast<size_t>(w) * h;
    for (size_t i = 0; i < n; ++i) {
        img.at(static_cast<int>(i % w), static_cast<int>(i / w), 0) = rgba[i * 4 + 0]; // R
        img.at(static_cast<int>(i % w), static_cast<int>(i / w), 1) = rgba[i * 4 + 1]; // G
        img.at(static_cast<int>(i % w), static_cast<int>(i / w), 2) = rgba[i * 4 + 2]; // B
    }
    return img;
}

EMSCRIPTEN_KEEPALIVE
void init_me_session(uint8_t* ref_ptr, int ref_w, int ref_h,
                     uint8_t* cur_ptr, int cur_w, int cur_h) {
    if (!ref_ptr || !cur_ptr) return;
    Image ref = rgbaToRgbImage(ref_ptr, ref_w, ref_h);
    Image cur = rgbaToRgbImage(cur_ptr, cur_w, cur_h);
    g_me.loadFrames(ref, cur);
    g_mvs.clear();
    g_search_steps.clear();
}

// Returns a malloc'd buffer of numBlocks × [int32 dx, int32 dy, float64 mad].
// Layout per entry: 4B dx | 4B dy | 8B mad = 16 bytes.
// Caller must free the pointer.
EMSCRIPTEN_KEEPALIVE
int run_motion_estimation(int block_size, int search_range, int algorithm) {
    if (g_me.frameWidth() == 0) return 0;
    g_mvs = (algorithm == 1)
        ? g_me.threeStepSearch(block_size, search_range)
        : g_me.fullSearch(block_size, search_range);

    const size_t n = g_mvs.size();
    // 4B dx + 4B dy + 8B mad = 16 bytes per vector
    uint8_t* buf = (uint8_t*)malloc(n * 16);
    if (!buf) return 0;

    for (size_t i = 0; i < n; ++i) {
        int32_t dx  = static_cast<int32_t>(g_mvs[i].dx);
        int32_t dy  = static_cast<int32_t>(g_mvs[i].dy);
        double  mad = g_mvs[i].mad;
        memcpy(buf + i * 16 + 0, &dx,  4);
        memcpy(buf + i * 16 + 4, &dy,  4);
        memcpy(buf + i * 16 + 8, &mad, 8);
    }
    return static_cast<int>(reinterpret_cast<uintptr_t>(buf));
}

EMSCRIPTEN_KEEPALIVE
int get_mv_count() {
    return static_cast<int>(g_mvs.size());
}

// Returns a malloc'd RGBA buffer (width × height × 4 bytes) of the residual.
// Caller must free.
EMSCRIPTEN_KEEPALIVE
int get_me_residual_ptr(int block_size) {
    if (g_mvs.empty() || g_me.frameWidth() == 0) return 0;

    Image residual = g_me.computeResidual(block_size, g_mvs);
    const int w = residual.width();
    const int h = residual.height();
    const size_t n = static_cast<size_t>(w) * h;

    uint8_t* buf = (uint8_t*)malloc(n * 4);
    if (!buf) return 0;

    for (size_t i = 0; i < n; ++i) {
        uint8_t v = static_cast<uint8_t>(
            std::max(0.0, std::min(residual.at(static_cast<int>(i % w),
                                               static_cast<int>(i / w), 0), 255.0)));
        buf[i * 4 + 0] = v;
        buf[i * 4 + 1] = v;
        buf[i * 4 + 2] = v;
        buf[i * 4 + 3] = 255;
    }
    return static_cast<int>(reinterpret_cast<uintptr_t>(buf));
}

// Returns a malloc'd int32 array [x0,y0, x1,y1, ...] of candidates for one block.
// Caller must free.
EMSCRIPTEN_KEEPALIVE
int get_search_steps(int bx, int by, int block_size, int search_range) {
    if (g_me.frameWidth() == 0) return 0;
    g_search_steps = g_me.getSearchSteps(bx, by, block_size, search_range);

    const size_t n = g_search_steps.size();
    int32_t* buf = (int32_t*)malloc(n * 2 * sizeof(int32_t));
    if (!buf) return 0;

    for (size_t i = 0; i < n; ++i) {
        buf[i * 2 + 0] = static_cast<int32_t>(g_search_steps[i].first);
        buf[i * 2 + 1] = static_cast<int32_t>(g_search_steps[i].second);
    }
    return static_cast<int>(reinterpret_cast<uintptr_t>(buf));
}

EMSCRIPTEN_KEEPALIVE
int get_search_step_count() {
    return static_cast<int>(g_search_steps.size());
}

} // extern "C"