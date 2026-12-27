#include "SeekPreview.h"
#include "platform/MediaIO.h"
#include "playback/MediaSource.h"

#include <QPainter>
#include <QTransform>
#include <QtConcurrentRun>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <utility>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/common.h>
#include <libavutil/display.h>
#include <libswscale/swscale.h>
}

namespace {
using MediaIO::Clock;

constexpr int PreviewDelayMs = 160;
constexpr int SmbPreviewDelayMs = 240;
constexpr int PreviewTimeoutMs = 4000;
constexpr int PreviewHeight = 96;
constexpr int IoBufferSize = 128 * 1024;
constexpr int64_t ReadBudget = 64 * 1024 * 1024;
constexpr int64_t ProbeSize = 2 * 1024 * 1024;

template<typename Type, void (*Free)(Type **)>
struct AvDeleter {
    void operator()(Type *object) const { Free(&object); }
};

template<typename Type, void (*Free)(Type **)>
using AvPtr = std::unique_ptr<Type, AvDeleter<Type, Free>>;

void freeAvio(AVIOContext **context)
{
    // avformat may replace the buffer that was originally passed to avio_alloc_context.
    av_freep(&(*context)->buffer);
    avio_context_free(context);
}

bool isSmb(const QUrl &url)
{
    return url.scheme() == QStringLiteral("smb");
}

QUrl previewSource(const QString &file)
{
    if (MediaSource::isAbsoluteLocalPath(file)) {
        return QUrl::fromLocalFile(file);
    }

    const QUrl url(file);
    if (url.isValid() && isSmb(url) && !url.host().isEmpty()) {
        return MediaSource::normalizeSmbUrl(url.adjusted(QUrl::RemovePassword));
    }
    if (url.isLocalFile() && MediaSource::isAbsoluteLocalPath(url.toLocalFile())) {
        return url;
    }
    return {};
}
}

struct SeekPreviewRequest {
    explicit SeekPreviewRequest(quint64 generation)
        : generation(generation),
          cancellation(MediaIO::makeCancellation(Clock::now() + std::chrono::milliseconds(PreviewTimeoutMs)))
    {
    }

    bool interrupted() const { return cancellation->interrupted(); }
    void cancel() const { cancellation->cancel(); }

    const quint64 generation;
    const std::unique_ptr<MediaIO::Cancellation> cancellation;
};

namespace {
struct Input {
    std::unique_ptr<MediaIO::Stream> stream;
    const SeekPreviewRequest &request;
    int64_t remaining = ReadBudget;
};

int interruptRead(void *data)
{
    return static_cast<const SeekPreviewRequest *>(data)->interrupted();
}

int readBytes(void *data, uint8_t *bytes, int size)
{
    auto &input = *static_cast<Input *>(data);
    if (input.request.interrupted()) {
        return AVERROR_EXIT;
    }
    if (input.remaining <= 0) {
        return AVERROR(EIO);
    }
    const auto count = input.stream->read(reinterpret_cast<char *>(bytes), std::min<int64_t>(size, input.remaining));
    if (input.request.interrupted()) {
        return AVERROR_EXIT;
    }
    if (count < 0) {
        return AVERROR(EIO);
    }
    if (count == 0) {
        return AVERROR_EOF;
    }
    input.remaining -= count;
    return static_cast<int>(count);
}

int64_t seekBytes(void *data, int64_t offset, int whence)
{
    const auto &input = *static_cast<Input *>(data);
    if (input.request.interrupted()) {
        return AVERROR_EXIT;
    }
    const int origin = whence & ~AVSEEK_FORCE;
    if (origin == AVSEEK_SIZE) {
        const auto size = input.stream->size();
        return size >= 0 ? size : AVERROR(ENOSYS);
    }
    if (origin != SEEK_SET && origin != SEEK_CUR && origin != SEEK_END) {
        return AVERROR(EINVAL);
    }
    const auto from = origin == SEEK_SET ? MediaIO::SeekFrom::Start
        : origin == SEEK_CUR ? MediaIO::SeekFrom::Current : MediaIO::SeekFrom::End;
    const auto position = input.stream->seek(offset, from);
    if (input.request.interrupted()) {
        return AVERROR_EXIT;
    }
    return position >= 0 ? position : AVERROR(EIO);
}

QImage frameImage(AVFormatContext *format, AVStream *stream, AVFrame *frame)
{
    const AVRational aspectRatio = av_guess_sample_aspect_ratio(format, stream, frame);
    const double pixelAspect = aspectRatio.num > 0 && aspectRatio.den > 0 ? av_q2d(aspectRatio) : 1.0;
    const QSizeF dimensions = QSizeF(frame->width * pixelAspect, frame->height).scaled(352, 192, Qt::KeepAspectRatio);
    QImage image(std::max(1, qRound(dimensions.width())), std::max(1, qRound(dimensions.height())), QImage::Format_RGB888);
    if (image.isNull()) {
        return {};
    }

    const std::unique_ptr<SwsContext, decltype(&sws_freeContext)> scale(
        sws_getContext(frame->width, frame->height, static_cast<AVPixelFormat>(frame->format),
                       image.width(), image.height(), AV_PIX_FMT_RGB24, SWS_BILINEAR, nullptr, nullptr, nullptr),
        &sws_freeContext);
    if (!scale) {
        return {};
    }
    const int colorSpace = frame->colorspace == AVCOL_SPC_BT709 ? SWS_CS_ITU709
        : frame->colorspace == AVCOL_SPC_BT2020_NCL || frame->colorspace == AVCOL_SPC_BT2020_CL ? SWS_CS_BT2020
        : SWS_CS_DEFAULT;
    const int *coefficients = sws_getCoefficients(colorSpace);
    sws_setColorspaceDetails(scale.get(), coefficients, frame->color_range == AVCOL_RANGE_JPEG,
                            coefficients, 1, 0, 1 << 16, 1 << 16);
    uint8_t *pixels[4] = {image.bits()};
    const int stride[4] = {static_cast<int>(image.bytesPerLine())};
    if (sws_scale(scale.get(), frame->data, frame->linesize, 0, frame->height, pixels, stride) < 0) {
        return {};
    }

#if LIBAVCODEC_VERSION_INT >= AV_VERSION_INT(60, 31, 102)
    const auto *parameters = stream->codecpar;
    const auto *matrix = av_packet_side_data_get(parameters->coded_side_data, parameters->nb_coded_side_data,
                                                  AV_PKT_DATA_DISPLAYMATRIX);
    const auto *matrixData = matrix ? matrix->data : nullptr;
    const size_t matrixSize = matrix ? matrix->size : 0;
#else
    size_t matrixSize = 0;
    const auto *matrixData = av_stream_get_side_data(stream, AV_PKT_DATA_DISPLAYMATRIX, &matrixSize);
#endif
    if (matrixData && matrixSize >= 9 * sizeof(int32_t)) {
        const auto rotation = av_display_rotation_get(reinterpret_cast<const int32_t *>(matrixData));
        if (std::isfinite(rotation) && std::abs(rotation) >= 1.0) {
            image = image.transformed(QTransform().rotate(-rotation), Qt::SmoothTransformation);
        }
    }
    return image;
}

QImage decodeFrame(const QUrl &source, int second, SeekPreviewRequest &request)
{
    Input input{MediaIO::openPreview(source, *request.cancellation), request};
    if (!input.stream || request.interrupted()) {
        return {};
    }

    auto *buffer = static_cast<uint8_t *>(av_malloc(IoBufferSize));
    if (!buffer) {
        return {};
    }
    const AvPtr<AVIOContext, freeAvio> io(avio_alloc_context(buffer, IoBufferSize, 0, &input,
                                                           readBytes, nullptr, seekBytes));
    if (!io) {
        av_free(buffer);
        return {};
    }

    AVFormatContext *context = avformat_alloc_context();
    if (!context) {
        return {};
    }
    context->pb = io.get();
    context->flags |= AVFMT_FLAG_CUSTOM_IO;
    context->probesize = ProbeSize;
    context->max_analyze_duration = AV_TIME_BASE;
    context->protocol_whitelist = av_strdup("none");
    context->io_open = +[](AVFormatContext *, AVIOContext **, const char *, int, AVDictionary **) {
        return AVERROR(EPERM);
    };
    context->interrupt_callback = {interruptRead, &request};

    // Probe the supplied stream without handing FFmpeg a URL it could log or reopen.
    const int opened = avformat_open_input(&context, nullptr, nullptr, nullptr);
    const AvPtr<AVFormatContext, avformat_close_input> format(context);
    if (opened < 0 || request.interrupted()) {
        return {};
    }

    const AVCodec *decoder = nullptr;
    int index = av_find_best_stream(format.get(), AVMEDIA_TYPE_VIDEO, -1, -1, &decoder, 0);
    if (index < 0 || format->streams[index]->codecpar->width <= 0) {
        if (avformat_find_stream_info(format.get(), nullptr) < 0 || request.interrupted()) {
            return {};
        }
        index = av_find_best_stream(format.get(), AVMEDIA_TYPE_VIDEO, -1, -1, &decoder, 0);
    }
    if (index < 0) {
        return {};
    }
    AVStream *stream = format->streams[index];
    if (stream->disposition & AV_DISPOSITION_ATTACHED_PIC) {
        return {};
    }

    const AvPtr<AVCodecContext, avcodec_free_context> codec(avcodec_alloc_context3(decoder));
    const AvPtr<AVPacket, av_packet_free> packet(av_packet_alloc());
    const AvPtr<AVFrame, av_frame_free> frame(av_frame_alloc());
    const AvPtr<AVFrame, av_frame_free> previous(av_frame_alloc());
    if (!codec || !packet || !frame || !previous || avcodec_parameters_to_context(codec.get(), stream->codecpar) < 0) {
        return {};
    }
    // Discard unrelated streams before seeking on network media. Preserve all
    // frames on the selected stream so previews stay frame-accurate.
    for (unsigned i = 0; i < format->nb_streams; ++i) {
        if (int(i) != index)
            format->streams[i]->discard = AVDISCARD_ALL;
    }
    codec->thread_count = 2;
    codec->max_pixels = 8192LL * 8192;
    if (avcodec_open2(codec.get(), decoder, nullptr) < 0) {
        return {};
    }

    int64_t target = av_rescale_q(second, AVRational{1, 1}, stream->time_base);
    if (stream->start_time != AV_NOPTS_VALUE) {
        target = av_sat_add64(target, stream->start_time);
    } else if (format->start_time != AV_NOPTS_VALUE) {
        target = av_sat_add64(target, av_rescale_q(format->start_time, AV_TIME_BASE_Q, stream->time_base));
    }
    if (second > 0 && av_seek_frame(format.get(), index, target, AVSEEK_FLAG_BACKWARD) < 0) {
        return {};
    }
    avcodec_flush_buffers(codec.get());

    auto receive = [&] {
        while (!request.interrupted() && avcodec_receive_frame(codec.get(), frame.get()) == 0) {
            if (frame->best_effort_timestamp == AV_NOPTS_VALUE || frame->best_effort_timestamp >= target) {
                return true;
            }
            av_frame_unref(previous.get());
            av_frame_move_ref(previous.get(), frame.get());
        }
        return false;
    };

    while (!request.interrupted() && av_read_frame(format.get(), packet.get()) >= 0) {
        const bool video = packet->stream_index == index;
        const int sent = video ? avcodec_send_packet(codec.get(), packet.get()) : 0;
        av_packet_unref(packet.get());
        if (video && sent >= 0 && receive()) {
            return frameImage(format.get(), stream, frame.get());
        }
        if (previous->width > 0 && Clock::now() + std::chrono::milliseconds(400) >= request.cancellation->deadline) {
            return frameImage(format.get(), stream, previous.get());
        }
    }
    if (request.interrupted()) {
        return {};
    }
    if (avcodec_send_packet(codec.get(), nullptr) >= 0 && receive()) {
        return frameImage(format.get(), stream, frame.get());
    }
    return previous->width > 0 ? frameImage(format.get(), stream, previous.get()) : QImage{};
}
}

SeekPreview::SeekPreview(QQuickItem *parent)
    : QQuickPaintedItem(parent)
{
    m_delay.setSingleShot(true);
    m_timeout.setSingleShot(true);
    m_timeout.setTimerType(Qt::PreciseTimer);
    connect(&m_delay, &QTimer::timeout, this, &SeekPreview::decode);
    connect(&m_timeout, &QTimer::timeout, this, [this] {
        if (m_active) {
            m_active->cancel();
        }
    });
    connect(&m_decoder, &QFutureWatcher<QImage>::finished, this, &SeekPreview::finishDecode);
}

SeekPreview::~SeekPreview()
{
    if (m_active) {
        m_active->cancel();
    }
}

void SeekPreview::request(const QString &file, int second)
{
    const QUrl source = previewSource(file);
    second = std::max(0, second);
    if (source == m_source && second == m_position) {
        if (m_delay.isActive()) {
            m_delay.start();
        }
        return;
    }

    ++m_generation;
    m_source = source;
    m_position = second;
    m_delay.stop();
    if (m_active) {
        m_active->cancel();
    }
    if (!m_frame.isNull()) {
        m_frame = {};
        setImplicitHeight(0);
        update();
    }
    if (!source.isEmpty()) {
        if (m_cachedSource != source) {
            m_cache.clear();
            m_cachedSource = source;
        }
        if (const auto *cached = m_cache.object(second)) {
            m_frame = *cached;
            setImplicitHeight(PreviewHeight);
            update();
            return;
        }
        m_delay.start(isSmb(source) ? SmbPreviewDelayMs : PreviewDelayMs);
    }
}

void SeekPreview::paint(QPainter *painter)
{
    if (m_frame.isNull()) {
        return;
    }
    const QSizeF size = QSizeF(m_frame.size()).scaled(boundingRect().size(), Qt::KeepAspectRatio);
    QRectF target(QPointF(), size);
    target.moveCenter(boundingRect().center());
    painter->setRenderHint(QPainter::SmoothPixmapTransform);
    painter->drawImage(target, m_frame);
}

void SeekPreview::decode()
{
    if (m_active || m_source.isEmpty()) {
        return;
    }
    m_active = std::make_shared<SeekPreviewRequest>(m_generation);
    m_timeout.start(PreviewTimeoutMs);
    m_decoder.setFuture(QtConcurrent::run([source = m_source, position = m_position, request = m_active] {
        return decodeFrame(source, position, *request);
    }));
}

void SeekPreview::finishDecode()
{
    m_timeout.stop();
    const auto finished = std::move(m_active);
    if (finished->generation == m_generation && !finished->interrupted()) {
        m_frame = m_decoder.result();
        if (!m_frame.isNull())
            m_cache.insert(m_position, new QImage(m_frame));
        setImplicitHeight(m_frame.isNull() ? 0 : PreviewHeight);
        update();
    }
    if (finished->generation != m_generation && !m_delay.isActive()) {
        decode();
    }
}
