#pragma once

#include "NativeResourceDataDX11.h"
#include <cstddef>
#include <cstdint>
#include <memory>

namespace native_dds
{
enum class SubmitStatus { Queued, Duplicate, Busy, Oversized, Unavailable };

struct Stats
{
    std::uint64_t reserved_bytes=0, peak_reserved_bytes=0, submitted=0, duplicates=0;
    std::uint64_t busy=0, oversized=0, taken=0, parse_us=0, cancelled=0;
    std::uint64_t level_generation=1, device_generation=1;
};

class Reservation;
class Queue;
class Prepared
{
    friend class Queue;
    // Destruction frees all payloads before returning their reservation.
    std::shared_ptr<Reservation> reservation;
    void Swap(Prepared&) noexcept;
public:
    std::vector<unsigned char> encoded;
    native_resource_data::Image image;
    std::string error;
    bool ok=false;
    std::uint64_t parse_us=0, copied_bytes=0, level_generation=0, device_generation=0;
    Prepared()=default;
    Prepared(const Prepared&)=delete;
    Prepared& operator=(const Prepared&)=delete;
    Prepared(Prepared&& other) noexcept { Swap(other); }
    Prepared& operator=(Prepared&& other) noexcept;
};

// Public operations belong to the render owner. Workers access only the
// owned byte vector and CPU parser. Budget is shared by all outstanding
// jobs, including Prepared instances while the owner is normalizing them.
class Queue
{
    class Impl;
    std::unique_ptr<Impl> impl;
public:
    explicit Queue(std::size_t budgetBytes=32u*1024*1024, bool detailedMetrics=false);
    ~Queue();
    Queue(const Queue&)=delete;
    Queue& operator=(const Queue&)=delete;
    bool Contains(const std::string& resolvedPath, unsigned lod) const;
    SubmitStatus Submit(const std::string& resolvedPath, unsigned lod, const unsigned char* encoded, std::size_t size);
    // Owner may retire this completed parse when any independent result will do.
    bool FirstReady(std::string& resolvedPath, unsigned& lod) const;
    bool Take(const std::string& resolvedPath, unsigned lod, Prepared& out, bool wait=true);
    bool IsCurrent(const Prepared& result) const;
    void CancelLevel();
    void CancelDevice();
    Stats GetStats() const;
};
}
