#pragma once
#include <string>
#include <cstdint>
namespace x2 {
class Machine;
class Video;
struct Snapshot {
    static bool transfer(Machine&, Video&, uint64_t, const std::string&, bool, std::string&);
};
} // namespace x2
