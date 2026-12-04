#include "stdafx.h"
#include "NativeModelPool.h"
#include <climits>
#include <cstring>

namespace
{
bool DecompressModelChunk(native_model::Bytes input, std::vector<std::uint8_t>& output, void*)
{
    // _decompressLZ is private in the shipped xrCore binary. Its public reader
    // entry point owns the decoded allocation through CTempReader::close().
    if (!input.data || input.size < sizeof(u32) || input.size > INT_MAX-2*sizeof(u32)) return false;
    u32 decoded_size;std::memcpy(&decoded_size,input.data,sizeof(decoded_size));
    // Source LZHUF Decode returns before resetting its global output for zero
    // length. No valid accessed model chunk is empty; reject that stale-pointer
    // case before asking xrCore to create a temporary reader.
    if (!decoded_size || decoded_size>INT_MAX) return false;
    std::vector<std::uint8_t> decoded(decoded_size);
    std::vector<std::uint8_t> framed(input.size+2*sizeof(u32));
    const u32 header[2]={CFS_CompressMark|1u,static_cast<u32>(input.size)};
    std::memcpy(framed.data(),header,sizeof(header));
    std::memcpy(framed.data()+sizeof(header),input.data,input.size);
    IReader source(framed.data(),static_cast<int>(framed.size()));
    IReader* reader=source.open_chunk(1);
    if (!reader) return false;
    const bool valid=reader->length()>=0&&static_cast<u32>(reader->length())==decoded_size;
    // All potentially allocating vector operations precede opening the core
    // reader. The copy and close below cannot leave its allocation stranded.
    if (valid&&decoded_size)std::memcpy(decoded.data(),reader->pointer(),decoded_size);
    reader->close();
    if (!valid)return false;
    output.swap(decoded);
    return true;
}
}
void NativeModelPool::SetGeometry(std::shared_ptr<const native_model::GeometryBank> normal,
                                std::shared_ptr<const native_model::GeometryBank> alternative)
{
    normal_ = std::move(normal); alternative_ = std::move(alternative);
}
IRender_Visual* NativeModelPool::LevelVisual(u32 id) const
{
    R_ASSERT2(level_visuals_ && id < level_visuals_->size(), "Native model child ID outside level visuals");
    return (*level_visuals_)[id];
}
std::shared_ptr<const native_model::VisualData> NativeModelPool::Decode(IReader* reader)
{
    R_ASSERT(reader);
    if (pending_reader_ == reader) return pending_data_;
    const auto position = reader->tell(); reader->rewind();
    const native_model::Bytes bytes{static_cast<const std::uint8_t*>(reader->pointer()), static_cast<std::size_t>(reader->length())};
    auto result = std::make_shared<native_model::VisualData>();
    auto options = DecodingOptions();
    std::string error;
    const bool valid = native_model::DecodeVisual(bytes, normal_.get(), alternative_.get(), *result, error, options);
    reader->seek(position);
    R_ASSERT2(valid, error.c_str());
    return result;
}
native_model::DecodeOptions NativeModelPool::DecodingOptions() const
{
    auto options = decode_options_; options.decompress_chunk = DecompressModelChunk;
    return options;
}
IRender_Visual* NativeModelPool::CreateChildDecoded(LPCSTR name, IReader* reader,
    std::shared_ptr<const native_model::VisualData> decoded)
{
    // Nested hierarchy loads alias the already decoded immutable child. No
    // second copy of the original skin/geometry payload is allocated.
    struct Restore
    {
        NativeModelPool& pool; IReader* reader;
        std::shared_ptr<const native_model::VisualData> data;
        ~Restore() { pool.pending_reader_ = reader; pool.pending_data_ = std::move(data); }
    } restore{*this, pending_reader_, pending_data_};
    pending_reader_ = reader; pending_data_ = std::move(decoded);
    return CreateChild(name, reader);
}
IRender_Visual* NativeModelPool::LoadDecoded(LPCSTR name, IReader* reader,
    std::shared_ptr<const native_model::VisualData> decoded)
{
    struct Restore
    {
        NativeModelPool& pool; IReader* reader;
        std::shared_ptr<const native_model::VisualData> data;
        ~Restore() { pool.pending_reader_ = reader; pool.pending_data_ = std::move(data); }
    } restore{*this, pending_reader_, pending_data_};
    pending_reader_ = reader; pending_data_ = std::move(decoded);
    return Instance_Load(name, reader, FALSE);
}
