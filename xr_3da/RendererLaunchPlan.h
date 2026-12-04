#pragma once
#include <cctype>
#include <cstddef>
#include <cstring>
#include <cstdlib>

// Allocation-free helpers, also used before xrCore initializes its allocator.
namespace RendererLaunchPlan
{
enum ReadResult { End, Token, Invalid };

inline size_t Length(const char* value)
{
    const char* end = value;
    while (*end) ++end;
    return static_cast<size_t>(end - value);
}

inline bool Equal(const char* left, const char* right)
{
    while (*left && *right)
        if (std::tolower(static_cast<unsigned char>(*left++)) !=
            std::tolower(static_cast<unsigned char>(*right++))) return false;
    return *left == *right;
}

inline bool Put(char* output, size_t capacity, size_t& length, char value)
{
    if (length + 1 >= capacity) return false;
    output[length++] = value;
    return true;
}

inline ReadResult Read(const char*& cursor, char* output, size_t capacity,
                       const char** rawBegin = 0, const char** rawEnd = 0)
{
    if (!cursor || !output || !capacity) return Invalid;
    while (*cursor && std::isspace(static_cast<unsigned char>(*cursor))) ++cursor;
    if (!*cursor) { output[0] = 0; return End; }
    if (rawBegin) *rawBegin = cursor;
    size_t length = 0;
    bool quoted = false;
    bool valid = true;
    while (*cursor && (quoted || !std::isspace(static_cast<unsigned char>(*cursor))))
    {
        size_t slashes = 0;
        while (*cursor == '\\') { ++slashes; ++cursor; }
        if (*cursor == '"')
        {
            for (size_t i = 0; i < slashes / 2; ++i) valid = Put(output, capacity, length, '\\') && valid;
            if (slashes & 1) valid = Put(output, capacity, length, '"') && valid;
            else quoted = !quoted;
            ++cursor;
        }
        else
        {
            for (size_t j = 0; j < slashes; ++j) valid = Put(output, capacity, length, '\\') && valid;
            if (!*cursor || (!quoted && std::isspace(static_cast<unsigned char>(*cursor)))) break;
            valid = Put(output, capacity, length, *cursor++) && valid;
        }
    }
    output[length] = 0;
    if (rawEnd) *rawEnd = cursor;
    return valid && !quoted ? Token : Invalid;
}

inline bool PreservedValueOption(const char* token)
{
    return Equal(token, "-fsltx") || Equal(token, "-ltx") || Equal(token, "-wf");
}

inline bool TakesValue(const char* token)
{
    return PreservedValueOption(token) || Equal(token, "-start") || Equal(token, "-load") ||
           Equal(token, "-benchmark") || Equal(token, "-batch_benchmark");
}

inline bool HasSwitch(const char* arguments, const char* option)
{
    char token[32768];
    const char* cursor = arguments;
    ReadResult result;
    while ((result = Read(cursor, token, sizeof(token))) == Token)
    {
        if (Equal(token, option)) return true;
        if (TakesValue(token) && Read(cursor, token, sizeof(token)) != Token) return false;
    }
    return false;
}

inline bool OptionValue(const char* arguments, const char* option, char* output, size_t capacity)
{
    char token[32768];
    const char* cursor = arguments;
    ReadResult result;
    while ((result = Read(cursor, token, sizeof(token))) == Token)
    {
        if (Equal(token, option)) return Read(cursor, output, capacity) == Token;
        if (TakesValue(token) && Read(cursor, token, sizeof(token)) != Token) return false;
    }
    return false;
}

inline int RendererId(const char* token)
{
    static const char* names[] = { "renderer_r1", "renderer_r2a", "renderer_r2", "renderer_r4" };
    for (int index = 0; index != 4; ++index) if (Equal(token, names[index])) return index;
    return -1;
}

inline bool ProfileRenderer(const char* line, int& preference)
{
    while (*line == ' ' || *line == '\t') ++line;
    if (std::strncmp(line, "renderer", 8) != 0 || (line[8] != ' ' && line[8] != '\t')) return false;
    line += 8;
    while (*line == ' ' || *line == '\t') ++line;
    char token[64];
    size_t length = 0;
    while (*line && !std::isspace(static_cast<unsigned char>(*line)))
        if (!Put(token, sizeof(token), length, *line++)) return false;
    token[length] = 0;
    while (*line && std::isspace(static_cast<unsigned char>(*line))) ++line;
    if (*line) return false;
    const int parsed = RendererId(token);
    if (parsed < 0) return false;
    preference = parsed;
    return true;
}

inline int ActiveRenderer(const char* arguments, int preference)
{
    if (HasSwitch(arguments, "-r4")) return 3;
    if (HasSwitch(arguments, "-r2a")) return 1;
    if (HasSwitch(arguments, "-r2")) return 2;
    if (HasSwitch(arguments, "-r1")) return 0;
    return preference >= 0 && preference <= 3 ? preference : 0;
}

inline bool ProfileInteger(const char* line, const char* command, int& value)
{
    while (*line == ' ' || *line == '\t') ++line;
    const size_t size = Length(command);
    if (std::strncmp(line, command, size) != 0 || (line[size] != ' ' && line[size] != '\t')) return false;
    line += size;
    char* end = 0;
    const long parsed = std::strtol(line, &end, 10);
    if (end == line || parsed < 0 || parsed > 4) return false;
    while (*end && std::isspace(static_cast<unsigned char>(*end))) ++end;
    if (*end) return false;
    value = static_cast<int>(parsed);
    return true;
}

inline bool Append(char* output, size_t capacity, size_t& length, const char* begin, size_t size)
{
    if (length >= capacity || size >= capacity - length) return false;
    std::memcpy(output + length, begin, size);
    length += size;
    output[length] = 0;
    return true;
}

inline bool BuildRestart(const char* executable, const char* commandLine, char* output, size_t capacity)
{
    if (!executable || !*executable || std::strchr(executable, '"') || !capacity) return false;
    size_t length = 0;
    output[0] = 0;
    if (!Append(output, capacity, length, "\"", 1) ||
        !Append(output, capacity, length, executable, Length(executable)) ||
        !Append(output, capacity, length, "\"", 1)) return false;
    const char* cursor = commandLine;
    char token[32768];
    if (Read(cursor, token, sizeof(token)) != Token) return false; // Executable argv[0].
    bool actionArguments = false;
    const char* begin = 0;
    const char* end = 0;
    ReadResult result;
    while ((result = Read(cursor, token, sizeof(token), &begin, &end)) == Token)
    {
        if (token[0] == '-') actionArguments = false;
        if (actionArguments) continue;
        if (Equal(token, "-start") || Equal(token, "-load") ||
            Equal(token, "-benchmark") || Equal(token, "-batch_benchmark"))
        {
            actionArguments = true;
            continue;
        }
        if (Equal(token, "-r1") || Equal(token, "-r2a") || Equal(token, "-r2") || Equal(token, "-r4") ||
            Equal(token, "-launcher") || Equal(token, "-smap1536") || Equal(token, "-smap2048") ||
            Equal(token, "-smap2560") || Equal(token, "-smap3072") || Equal(token, "-smap4096")) continue;
        if (!Append(output, capacity, length, " ", 1) ||
            !Append(output, capacity, length, begin, static_cast<size_t>(end - begin))) return false;
        if (PreservedValueOption(token))
        {
            if (Read(cursor, token, sizeof(token), &begin, &end) != Token) return false;
            if (!Append(output, capacity, length, " ", 1) ||
                !Append(output, capacity, length, begin, static_cast<size_t>(end - begin))) return false;
        }
    }
    return result == End;
}
}
