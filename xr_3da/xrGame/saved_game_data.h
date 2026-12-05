#pragma once

// The save envelope is three little-endian u32s followed by one LZO1X stream.
// Both the simulator and the menu must validate the same bytes before reading.
class SavedGameData {
public:
    SavedGameData() : data(nullptr), size(0) {}
    ~SavedGameData() { xr_free(data); }
    SavedGameData(const SavedGameData&) = delete;
    SavedGameData& operator=(const SavedGameData&) = delete;

    // Returns a diagnostic on failure. The input reader's position is preserved.
    const char* decode(IReader& file);
    static const char* write(LPCSTR path, const void* input, u32 bytes, u32& written);
    u8* data;
    u32 size;
};
