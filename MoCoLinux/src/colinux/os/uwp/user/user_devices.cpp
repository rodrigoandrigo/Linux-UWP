/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "user_devices.h"
#include <algorithm>
#include <cstring>

namespace moco { namespace uwp {
UserDevices::UserDevices() : pixels_(std::size_t(Width) * Height, 0xff000000) {}
std::int64_t UserDevices::ConsoleRead(UserAddressSpace& memory, std::uint64_t address, std::size_t count)
{
    if (!count) return 0;
    std::lock_guard<std::mutex> lock(mutex_);
    if (inputBytes_.empty()) return inputClosed_ ? 0 : -11;
    const auto size = (std::min)(count, inputBytes_.size());
    std::vector<unsigned char> bytes(inputBytes_.begin(), inputBytes_.begin() + size);
    if (!memory.CopyOut(address, bytes.data(), bytes.size())) return -14;
    inputBytes_.erase(inputBytes_.begin(), inputBytes_.begin() + size);
    return static_cast<std::int64_t>(size);
}
std::int64_t UserDevices::ConsoleWrite(UserAddressSpace& memory, std::uint64_t address, std::size_t count)
{
    if (!count) return 0;
    std::lock_guard<std::mutex> lock(mutex_);
    const auto size = (std::min)(count, ConsoleLimit - output_.size());
    if (!size) return -11;
    std::string bytes(size, '\0');
    if (!memory.CopyIn(&bytes[0], address, size)) return -14;
    output_ += bytes;
    return static_cast<std::int64_t>(size);
}
bool UserDevices::FeedConsole(const std::string& bytes)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (inputClosed_ || bytes.size() > ConsoleLimit - inputBytes_.size()) return false;
    inputBytes_.insert(inputBytes_.end(), bytes.begin(), bytes.end());
    return true;
}
void UserDevices::CloseConsoleInput()
{
    std::lock_guard<std::mutex> lock(mutex_);
    inputClosed_ = true;
}
std::uint16_t UserDevices::ConsolePoll(bool writing) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (writing) return output_.size() < ConsoleLimit ? 0x104 : 0; // OUT | WRNORM
    return static_cast<std::uint16_t>((!inputBytes_.empty() || inputClosed_ ? 0x41 : 0) |
        (inputClosed_ ? 0x10 : 0)); // IN | RDNORM, HUP on closed input
}
std::string UserDevices::TakeConsoleOutput()
{
    std::lock_guard<std::mutex> lock(mutex_);
    std::string result;
    result.swap(output_);
    return result;
}
bool UserDevices::PushInput(const HostInput& input)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (events_.size() == InputLimit) return false;
    events_.push_back(input);
    return true;
}
bool UserDevices::PopInput(HostInput& input)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (events_.empty()) return false;
    input = events_.front();
    events_.pop_front();
    return true;
}
bool UserDevices::WritePixels(unsigned x, unsigned y, unsigned width, unsigned height,
    const void* source, std::size_t sourceBytes, std::size_t pitch)
{
    if (!source || !width || !height || x >= Width || y >= Height ||
        width > Width - x || height > Height - y || pitch < std::size_t(width) * 4) return false;
    const auto row = std::size_t(width) * 4;
    // Division avoids overflow for a malicious row pitch.
    if (sourceBytes < row || (height > 1 && pitch > (sourceBytes - row) / (height - 1))) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    const auto bytes = static_cast<const unsigned char*>(source);
    for (unsigned i = 0; i < height; ++i)
        std::memcpy(pixels_.data() + std::size_t(y + i) * Width + x, bytes + std::size_t(i) * pitch, row);
    ++generation_;
    return true;
}
bool UserDevices::Snapshot(std::uint64_t& generation, std::vector<std::uint32_t>& pixels) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (generation == generation_) return false;
    pixels = pixels_;
    generation = generation_;
    return true;
}
} }
