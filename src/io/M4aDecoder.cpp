#include "M4aDecoder.h"
#include "AudioFiles.h"

extern "C"
{
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/dict.h>
#include <libswresample/swresample.h>
}

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>

namespace juststem
{
namespace
{
[[noreturn]] void fail (const std::string& why) { throw std::runtime_error ("Couldn't read this M4A file: " + why); }

void requireSuccess (int result, const char* action)
{
    if (result >= 0) return;
    char message[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror (result, message, sizeof (message));
    fail (std::string (action) + ": " + message);
}

template <auto Free>
struct AvDeleter
{
    template <typename T>
    void operator() (T* ptr) const { Free (&ptr); }
};
} // namespace

bool isMp4File (const juce::File& file)
{
    juce::FileInputStream in (file);
    char header[8]{};
    return in.openedOk() && in.read (header, 8) == 8 && std::memcmp (header + 4, "ftyp", 4) == 0;
}

DecodedAudio decodeM4a (const juce::File& file, double maxSeconds)
{
    AVFormatContext* input = nullptr;
    requireSuccess (avformat_open_input (&input, file.getFullPathName().toRawUTF8(), av_find_input_format ("mov"), nullptr),
                    "opening the MP4 container");
    const std::unique_ptr<AVFormatContext, AvDeleter<avformat_close_input>> format (input);

    const AVStream* stream = nullptr;
    for (unsigned int i = 0; i < format->nb_streams; ++i)
    {
        if (format->streams[i]->codecpar->codec_id == AV_CODEC_ID_AAC)
        {
            stream = format->streams[i];
            break;
        }
    }
    if (stream == nullptr) fail ("it contains no AAC audio");

    const double duration = stream->duration > 0 ? static_cast<double> (stream->duration) * av_q2d (stream->time_base) : 0;
    // Allow for AAC priming/padding in the container's duration. Check the actual output below.
    if (duration > maxSeconds + 1.0) throw songTooLong (maxSeconds);

    const auto* codec = avcodec_find_decoder (AV_CODEC_ID_AAC);
    if (codec == nullptr) fail ("AAC decoding is unavailable");
    const std::unique_ptr<AVCodecContext, AvDeleter<avcodec_free_context>> decoder (avcodec_alloc_context3 (codec));
    const std::unique_ptr<AVPacket, AvDeleter<av_packet_free>> packet (av_packet_alloc());
    const std::unique_ptr<AVFrame, AvDeleter<av_frame_free>> frame (av_frame_alloc());
    if (!decoder || !packet || !frame) fail ("out of memory");

    requireSuccess (avcodec_parameters_to_context (decoder.get(), stream->codecpar), "reading AAC settings");
    decoder->pkt_timebase = stream->time_base;
    requireSuccess (avcodec_open2 (decoder.get(), codec, nullptr), "opening the AAC decoder");

    // FFmpeg handles start trimming via packet side data, including MP4 edits and iTunSMPB priming.
    // Use the iTunes original sample count when present, since the packet duration can include padding.
    const auto* gapless = av_dict_get (format->metadata, "iTunSMPB", nullptr, 0);
    unsigned long long originalLength = 0;
    if (gapless != nullptr)
        std::sscanf (gapless->value, "%*x %*x %*x %16llx", &originalLength);

    DecodedAudio out;
    bool firstPacket = true;
    bool untaggedPriming = false;
    const std::unique_ptr<AVFrame, AvDeleter<av_frame_free>> converted (av_frame_alloc());
    if (!converted) fail ("out of memory");
    int channels = 0;
    int outputRate = 0;
    std::unique_ptr<SwrContext, AvDeleter<swr_free>> converter;
    auto receive = [&]
    {
        int status;
        while ((status = avcodec_receive_frame (decoder.get(), frame.get())) >= 0)
        {
            const int rate = frame->sample_rate;
            if (rate < 8000 || rate > 384000) fail ("unsupported AAC sample rate");

            if (!converter)
            {
                channels = frame->ch_layout.nb_channels == 1 ? 1 : 2;
                AVChannelLayout layout{};
                av_channel_layout_default (&layout, channels);
                SwrContext* context = nullptr;
                const int result = swr_alloc_set_opts2 (&context, &layout, AV_SAMPLE_FMT_FLT, rate, &frame->ch_layout,
                                                        static_cast<AVSampleFormat> (frame->format), rate, 0, nullptr);
                converter.reset (context);
                requireSuccess (result, "setting up channel conversion");
                requireSuccess (swr_init (converter.get()), "initializing channel conversion");
                outputRate = rate;
                out.sampleRate = rate;
            }

            // Only convert sample format and channel layout. Sample-rate conversion stays in r8brain.
            if (rate != outputRate) fail ("the AAC sample rate changes midstream");
            converted->format = AV_SAMPLE_FMT_FLT;
            converted->sample_rate = rate;
            av_channel_layout_default (&converted->ch_layout, channels);
            requireSuccess (swr_convert_frame (converter.get(), converted.get(), frame.get()), "converting AAC samples");
            const auto* samples = reinterpret_cast<const float*> (converted->data[0]);
            const int count = converted->nb_samples;

            if (static_cast<double> (out.left.size()) + count > (maxSeconds + 1.0) * rate)
                throw songTooLong (maxSeconds);

            for (int i = 0; i < count * channels; i += channels)
            {
                out.left.push_back (samples[static_cast<std::size_t> (i)]);
                out.right.push_back (samples[static_cast<std::size_t> (i + channels - 1)]);
            }
            av_frame_unref (frame.get());
            av_frame_unref (converted.get());
        }
        if (status != AVERROR (EAGAIN) && status != AVERROR_EOF)
            requireSuccess (status, "decoding AAC");
    };

    int status;
    while ((status = av_read_frame (format.get(), packet.get())) >= 0)
    {
        if (packet->stream_index == stream->index)
        {
            constexpr int maxAacPacketBytes = 65536;
            if (packet->size > maxAacPacketBytes || (packet->flags & AV_PKT_FLAG_CORRUPT) != 0)
                fail ("it is truncated or damaged");
            if (firstPacket)
            {
                // Retain the Apple priming assumption for untagged streams such as YouTube's fragments.
                untaggedPriming = gapless == nullptr && stream->nb_frames == 0
                                  && av_packet_get_side_data (packet.get(), AV_PKT_DATA_SKIP_SAMPLES, nullptr) == nullptr;
                firstPacket = false;
            }
            requireSuccess (avcodec_send_packet (decoder.get(), packet.get()), "reading an AAC packet");
            receive();
        }
        av_packet_unref (packet.get());
    }
    if (status != AVERROR_EOF) requireSuccess (status, "reading the MP4 container");
    requireSuccess (avcodec_send_packet (decoder.get(), nullptr), "flushing the AAC decoder");
    receive();

    if (out.left.empty()) fail ("no audio could be decoded");
    auto length = out.left.size();
    if (duration > 0 && duration * out.sampleRate < static_cast<double> (length))
        length = static_cast<std::size_t> (duration * out.sampleRate + 0.5);
    // HE-AAC can decode at twice the track's core clock.
    const auto sampleScale = av_cmp_q (stream->time_base, { 2, outputRate }) == 0 ? 2u : 1u;
    if (originalLength > 0 && originalLength <= length / sampleScale)
        length = static_cast<std::size_t> (originalLength) * sampleScale;

    const auto skip = untaggedPriming ? std::min<std::size_t> (length, 2112 * sampleScale) : 0;
    out.left.resize (length);
    out.right.resize (length);
    out.left.erase (out.left.begin(), out.left.begin() + static_cast<std::ptrdiff_t> (skip));
    out.right.erase (out.right.begin(), out.right.begin() + static_cast<std::ptrdiff_t> (skip));
    if (length == skip) fail ("no audio could be decoded");
    if (static_cast<double> (out.left.size()) > maxSeconds * out.sampleRate) throw songTooLong (maxSeconds);
    return out;
}
} // namespace juststem
