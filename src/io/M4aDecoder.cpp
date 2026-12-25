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
template <auto Free>
struct AvDeleter
{
    template <typename T>
    void operator() (T* ptr) const { Free (&ptr); }
};

/** The AAC track of an MP4, or an MP3. */
DecodedAudio decodeCompressed (const juce::File& file, double maxSeconds, bool mp4)
{
    av_log_set_level (AV_LOG_QUIET); // what goes wrong is thrown, not printed on the host's console
    const auto fail = [&file] (const std::string& why)
    { throw std::runtime_error ("Couldn't read \"" + file.getFileName().toStdString() + "\": " + why); };
    const auto requireSuccess = [&] (int result, const char* action)
    {
        if (result >= 0) return;
        char message[AV_ERROR_MAX_STRING_SIZE]{};
        av_strerror (result, message, sizeof (message));
        fail (std::string (action) + ": " + message);
    };

    const auto codecId = mp4 ? AV_CODEC_ID_AAC : AV_CODEC_ID_MP3;
    AVFormatContext* input = nullptr;
    const int opened = avformat_open_input (&input, file.getFullPathName().toRawUTF8(),
                                            mp4 ? av_find_input_format ("mov") : nullptr, nullptr);
    if (opened == AVERROR_INVALIDDATA) fail ("it's damaged, or not in an audio format justStem supports");
    requireSuccess (opened, "opening the file");
    const std::unique_ptr<AVFormatContext, AvDeleter<avformat_close_input>> format (input);

    const AVStream* stream = nullptr;
    for (unsigned int i = 0; i < format->nb_streams; ++i)
    {
        if (format->streams[i]->codecpar->codec_id == codecId)
        {
            stream = format->streams[i];
            break;
        }
    }
    if (stream == nullptr) fail (mp4 ? "it contains no AAC audio" : "it contains no MP3 audio");

    const double duration = stream->duration > 0 ? static_cast<double> (stream->duration) * av_q2d (stream->time_base) : 0;
    // Allow for priming/padding in the container's duration. Check the actual output below.
    if (duration > maxSeconds + 1.0) throw songTooLong (maxSeconds);

    const auto* codec = avcodec_find_decoder (codecId);
    if (codec == nullptr) fail ("the audio decoder is unavailable");
    const std::unique_ptr<AVCodecContext, AvDeleter<avcodec_free_context>> decoder (avcodec_alloc_context3 (codec));
    const std::unique_ptr<AVPacket, AvDeleter<av_packet_free>> packet (av_packet_alloc());
    const std::unique_ptr<AVFrame, AvDeleter<av_frame_free>> frame (av_frame_alloc());
    if (!decoder || !packet || !frame) fail ("out of memory");

    requireSuccess (avcodec_parameters_to_context (decoder.get(), stream->codecpar), "reading audio settings");
    decoder->pkt_timebase = stream->time_base;
    requireSuccess (avcodec_open2 (decoder.get(), codec, nullptr), "opening the audio decoder");

    // FFmpeg handles start trimming via packet side data, including MP4 edits and iTunSMPB priming.
    // Use the iTunes original sample count when present, since the packet duration can include padding.
    const auto* gapless = mp4 ? av_dict_get (format->metadata, "iTunSMPB", nullptr, 0) : nullptr;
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
            if (rate < 8000 || rate > 384000) fail ("unsupported sample rate");

            if (!converter)
            {
                channels = frame->ch_layout.nb_channels == 1 ? 1 : 2;
                AVChannelLayout layout{};
                av_channel_layout_default (&layout, channels);
                SwrContext* context = nullptr;
                const int result = swr_alloc_set_opts2 (&context, &layout, AV_SAMPLE_FMT_FLTP, rate, &frame->ch_layout,
                                                        static_cast<AVSampleFormat> (frame->format), rate, 0, nullptr);
                converter.reset (context);
                requireSuccess (result, "setting up channel conversion");
                requireSuccess (swr_init (converter.get()), "initializing channel conversion");
                outputRate = rate;
                out.sampleRate = rate;
                if (duration > 0.0)
                {
                    const double secs = std::min ({ duration + 0.5, maxSeconds + 1.0, 600.0 });
                    const auto expected = static_cast<std::size_t> (secs * rate);
                    out.left.reserve (expected);
                    out.right.reserve (expected);
                }
            }

            // Only convert sample format and channel layout. Sample-rate conversion stays in r8brain.
            if (rate != outputRate) fail ("the sample rate changes midstream");
            converted->format = AV_SAMPLE_FMT_FLTP;
            converted->sample_rate = rate;
            av_channel_layout_default (&converted->ch_layout, channels);
            requireSuccess (swr_convert_frame (converter.get(), converted.get(), frame.get()), "converting samples");
            const int count = converted->nb_samples;

            if (static_cast<double> (out.left.size()) + count > (maxSeconds + 1.0) * rate)
                throw songTooLong (maxSeconds);

            if (count > 0)
            {
                const auto* left = reinterpret_cast<const float*> (converted->data[0]);
                const auto* right = reinterpret_cast<const float*> (converted->data[channels > 1 ? 1 : 0]);
                out.left.insert (out.left.end(), left, left + count);
                out.right.insert (out.right.end(), right, right + count);
            }
            av_frame_unref (frame.get());
            av_frame_unref (converted.get());
        }
        if (status != AVERROR (EAGAIN) && status != AVERROR_EOF)
            requireSuccess (status, "decoding audio");
    };

    int status;
    while ((status = av_read_frame (format.get(), packet.get())) >= 0)
    {
        if (packet->stream_index == stream->index)
        {
            constexpr int maxPacketBytes = 65536;
            if (packet->size > maxPacketBytes || (packet->flags & AV_PKT_FLAG_CORRUPT) != 0)
                fail ("it is truncated or damaged");
            if (firstPacket)
            {
                // Retain the existing fallback delay for untagged MP3 and some MP4 fragments.
                const bool tagged = av_packet_get_side_data (packet.get(), AV_PKT_DATA_SKIP_SAMPLES, nullptr) != nullptr;
                untaggedPriming = !tagged && (!mp4 || (gapless == nullptr && stream->nb_frames == 0));
                firstPacket = false;
            }
            requireSuccess (avcodec_send_packet (decoder.get(), packet.get()), "reading an audio packet");
            receive();
        }
        av_packet_unref (packet.get());
    }
    if (status != AVERROR_EOF) requireSuccess (status, "reading the audio container");
    requireSuccess (avcodec_send_packet (decoder.get(), nullptr), "flushing the audio decoder");
    receive();

    if (out.left.empty()) fail ("no audio could be decoded");
    auto length = out.left.size();
    if (mp4 && duration > 0 && duration * out.sampleRate < static_cast<double> (length))
        length = static_cast<std::size_t> (duration * out.sampleRate + 0.5);
    // HE-AAC can decode at twice the track's core clock.
    const auto sampleScale = mp4 && av_cmp_q (stream->time_base, { 2, outputRate }) == 0 ? 2u : 1u;
    if (originalLength > 0 && originalLength <= length / sampleScale)
        length = static_cast<std::size_t> (originalLength) * sampleScale;

    const auto skip = untaggedPriming ? std::min<std::size_t> (length, mp4 ? 2112 * sampleScale : 529u) : 0;
    out.left.resize (length);
    out.right.resize (length);
    out.left.erase (out.left.begin(), out.left.begin() + static_cast<std::ptrdiff_t> (skip));
    out.right.erase (out.right.begin(), out.right.begin() + static_cast<std::ptrdiff_t> (skip));
    if (length == skip) fail ("no audio could be decoded");
    if (static_cast<double> (out.left.size()) > maxSeconds * out.sampleRate) throw songTooLong (maxSeconds);
    return out;
}
} // namespace

bool isMp4File (const juce::File& file)
{
    juce::FileInputStream in (file);
    char header[8]{};
    return in.openedOk() && in.read (header, 8) == 8 && std::memcmp (header + 4, "ftyp", 4) == 0;
}

DecodedAudio decodeM4a (const juce::File& file, double maxSeconds) { return decodeCompressed (file, maxSeconds, true); }
DecodedAudio decodeMp3 (const juce::File& file, double maxSeconds)
{
    return decodeCompressed (file, maxSeconds, false);
}
} // namespace juststem
