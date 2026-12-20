#include "helper/span_reader.h"
#include "helper/span_writer.h"
#include "audio/audio_core/audio_fifo_queue.h"
#include "lunca/common/packet.h"
#include "media/base/seekable_buffer.h"
#include "check.h"

int main() {
    std::uint8_t data[] = {1, 2, 3, 4};
    XER::Helper::SpanWriter writer(data, sizeof data);
    CHECK(writer.WriteU8(5) && !writer.Write(data, SIZE_MAX));
    CHECK(!writer.Write(nullptr, 1) && writer.Write(data, 3));
    CHECK(data[1] == 5 && data[3] == 3);
    std::vector<std::uint8_t> vec{1, 2, 3};
    CHECK(XER::Helper::SpanWriter(&vec).Write(vec.data() + 1, 2));
    CHECK(vec == std::vector<std::uint8_t>{1, 2, 3, 2, 3});
    XER::Helper::SpanReader reader(vec.data(), vec.size());
    std::uint32_t v = 0;
    CHECK(!reader.ReadU32(nullptr) && reader.ReadU32BE(&v) && v == 0x01020302);
    CHECK(!reader.ReadU32(&v) && reader.remaining() == 1);
    std::string s = "before";
    CHECK(XER::Helper::SpanReader(nullptr, 4).ReadString(0, &s) && s.empty());

    Lunca::Common::AudioPacket packet({0x04030201, 0x0605, 0x0807});
    packet.SetPayload({9});
    const auto wire = packet.Serialize();
    CHECK(wire == std::vector<std::uint8_t>{1,2,3,4,5,6,7,8,9});
    Lunca::Common::AudioPacket decoded;
    CHECK(decoded.Deserialize(wire) && decoded.IsValid());
    for (std::size_t i = 0; i < wire.size(); ++i)
        CHECK(!decoded.Deserialize({wire.begin(), wire.begin() + i}));
    CHECK(!decoded.Deserialize(std::vector<std::uint8_t>(9)));
    CHECK(decoded.Serialize() == wire);

    XER::Media::SeekableBuffer buf;
    buf.Append(wire.data(), 3, 10);
    buf.Append(wire.data() + 3, 6, 20);
    CHECK(!buf.Read(nullptr, 1, nullptr) && !buf.Peek(nullptr, 1));
    buf.Skip(5);
    XER::Media::TimeTicks ts = 0;
    CHECK(buf.Read(data, 1, &ts) == 1 && ts == 20 && data[0] == 6);
    CHECK(!buf.SeekBackward(10) && buf.SeekBackward(20) && buf.size() == 6);
    buf.Skip(SIZE_MAX);
    CHECK(buf.empty());

    XER::Audio::Core::AudioFIFOQueue fifo(3);
    float l[] = {1, 2}, r[] = {3, 4};
    float* channels[] = {l, r};
    CHECK(fifo.Write(channels, 2, 2) == 2);
    CHECK(fifo.Write(l + 1, 1) == 1);
    CHECK(fifo.Read(channels, 2, 2) == 1 && fifo.GetAvailableFrames() == 1);
    CHECK(fifo.Write(r + 1, 1) == 1);
    CHECK(fifo.Read(channels, 2, 1) == 1 && l[0] == 2 && r[0] == 4);
    CHECK(fifo.GetTotalRead() == 4 && fifo.GetOverflowCount() == 1);
    fifo.Reset();
    CHECK(fifo.IsEmpty() && !fifo.GetTotalWritten() && !fifo.GetTotalRead());
}
