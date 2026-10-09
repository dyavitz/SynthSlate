#include "synth_midi_parser.h"

namespace synthslate {
namespace {

static uint8_t messageDataLength(uint8_t status) {
    const uint8_t type = static_cast<uint8_t>(status & 0xF0U);
    return ((type == 0xC0U) || (type == 0xD0U)) ? 1U : 2U;
}

} // namespace

MidiStreamParser::MidiStreamParser() { reset(); }

void MidiStreamParser::reset() {
    runningStatus_ = 0U;
    data_[0] = 0U;
    data_[1] = 0U;
    dataCount_ = 0U;
}

bool MidiStreamParser::pushByte(uint8_t byte, MidiMessage *message) {
    if (message == 0) {
        return false;
    }
    if (byte >= 0xF8U) {
        return false;
    }
    if ((byte & 0x80U) != 0U) {
        runningStatus_ = (byte < 0xF0U) ? byte : 0U;
        dataCount_ = 0U;
        return false;
    }
    if (runningStatus_ == 0U) {
        return false;
    }

    data_[dataCount_++] = static_cast<uint8_t>(byte & 0x7FU);
    const uint8_t needed = messageDataLength(runningStatus_);
    if (dataCount_ < needed) {
        return false;
    }
    message->status = runningStatus_;
    message->data1 = data_[0];
    message->data2 = (needed == 2U) ? data_[1] : 0U;
    dataCount_ = 0U;
    return true;
}

} // namespace synthslate
