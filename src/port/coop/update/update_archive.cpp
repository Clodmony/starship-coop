#include "update_internal.h"

#if defined(COOP_IN_GAME_UPDATE)

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include <zip.h>
#include <zlib.h>

namespace CoopUpdate {
namespace {

namespace fs = std::filesystem;

bool SafeMemberPath(const std::string& name, std::string* relativeOut, std::string* error) {
    if (name.empty() || name.find('\0') != std::string::npos) {
        *error = "archive member has an unsafe path: '" + name + "'";
        return false;
    }
    std::string normalized = name;
    std::replace(normalized.begin(), normalized.end(), '\\', '/');
    if (normalized.front() == '/' || (normalized.size() >= 2 && std::isalpha(static_cast<unsigned char>(normalized[0])) &&
                                      normalized[1] == ':')) {
        *error = "archive member has an unsafe path: '" + name + "'";
        return false;
    }
    std::vector<std::string> parts;
    size_t start = 0;
    while (start <= normalized.size()) {
        const size_t slash = normalized.find('/', start);
        const std::string part = normalized.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
        if (!part.empty() && part != ".") {
            if (part == ".." || part.find(':') != std::string::npos) {
                *error = "archive member has an unsafe path: '" + name + "'";
                return false;
            }
            parts.push_back(part);
        }
        if (slash == std::string::npos) {
            break;
        }
        start = slash + 1;
    }
    if (parts.empty()) {
        *error = "archive member has an unsafe path: '" + name + "'";
        return false;
    }
    std::string relative;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i != 0) {
            relative += '/';
        }
        relative += parts[i];
    }
    *relativeOut = relative;
    return true;
}

bool EnsureParent(const fs::path& target, std::string* error) {
    std::error_code ec;
    const fs::path parent = target.parent_path();
    if (!parent.empty()) {
        fs::create_directories(parent, ec);
        if (ec) {
            *error = "cannot create folder " + PathToUtf8(parent) + ": " + ec.message();
            return false;
        }
    }
    return true;
}

void SetMode(const fs::path& target, unsigned mode) {
#if !defined(_WIN32)
    if (mode != 0) {
        std::error_code ec;
        fs::permissions(target, static_cast<fs::perms>(mode & 0777), fs::perm_options::replace, ec);
    }
#else
    (void) target;
    (void) mode;
#endif
}

bool FinishStaging(const fs::path& staging, std::string* rootOut, std::string* error) {
    std::error_code ec;
    std::vector<fs::path> entries;
    for (fs::directory_iterator it(staging, ec), end; !ec && it != end; it.increment(ec)) {
        entries.push_back(it->path());
    }
    if (ec) {
        *error = "cannot read unpacked folder: " + ec.message();
        return false;
    }
    if (entries.size() != 1 || !fs::is_directory(entries[0], ec) || ec) {
        *error = "release archive must hold one top-level folder";
        return false;
    }
    *rootOut = PathToUtf8(entries[0]);
    return true;
}

bool ExtractZip(const fs::path& archivePath, const fs::path& staging, std::string* rootOut, std::string* error) {
    zip_error_t zipErr;
    zip_error_init(&zipErr);
    zip_source_t* source = nullptr;
#if defined(_WIN32)
    source = zip_source_win32w_create(archivePath.c_str(), 0, -1, &zipErr);
#else
    const std::string archiveText = PathToUtf8(archivePath);
    source = zip_source_file_create(archiveText.c_str(), 0, -1, &zipErr);
#endif
    zip_t* archive = source != nullptr ? zip_open_from_source(source, ZIP_RDONLY, &zipErr) : nullptr;
    if (archive == nullptr) {
        *error = "cannot unpack " + PathToUtf8(archivePath.filename()) + ": " + zip_error_strerror(&zipErr);
        zip_error_fini(&zipErr);
        return false;
    }
    zip_error_fini(&zipErr);

    const zip_int64_t count = zip_get_num_entries(archive, 0);
    std::vector<char> buffer(64 * 1024);
    for (zip_int64_t i = 0; i < count; ++i) {
        zip_stat_t stat;
        zip_stat_init(&stat);
        if (zip_stat_index(archive, i, 0, &stat) != 0 || stat.name == nullptr) {
            *error = "cannot unpack " + PathToUtf8(archivePath.filename()) + ": cannot read archive entry";
            zip_close(archive);
            return false;
        }
        const std::string name = stat.name;
        std::string relative;
        if (!SafeMemberPath(name, &relative, error)) {
            zip_close(archive);
            return false;
        }

        zip_uint8_t opsys = 0;
        zip_uint32_t attributes = 0;
        unsigned mode = 0;
        if (zip_file_get_external_attributes(archive, i, 0, &opsys, &attributes) == 0 && opsys == ZIP_OPSYS_UNIX) {
            mode = static_cast<unsigned>((attributes >> 16) & 0xffff);
            const unsigned type = mode & 0170000;
            if (type == 0120000) {
                *error = "archive member is a symbolic link: '" + name + "'";
                zip_close(archive);
                return false;
            }
            if (type != 0 && type != 0100000 && type != 0040000) {
                *error = "archive member is not a regular file: '" + name + "'";
                zip_close(archive);
                return false;
            }
        }
        const bool isDirectory = (!name.empty() && name.back() == '/') || ((mode & 0170000) == 0040000);
        if (isDirectory) {
            continue;
        }

        const fs::path target = staging / PathFromUtf8(relative);
        if (!EnsureParent(target, error)) {
            zip_close(archive);
            return false;
        }
        zip_file_t* entry = zip_fopen_index(archive, i, 0);
        if (entry == nullptr) {
            *error = "cannot unpack " + PathToUtf8(archivePath.filename()) + ": " + zip_strerror(archive);
            zip_close(archive);
            return false;
        }
        FILE* out = nullptr;
#if defined(_WIN32)
        out = _wfopen(target.c_str(), L"wb");
#else
        out = std::fopen(target.c_str(), "wb");
#endif
        if (out == nullptr) {
            *error = "cannot write " + PathToUtf8(target) + ": " + std::strerror(errno);
            zip_fclose(entry);
            zip_close(archive);
            return false;
        }
        zip_int64_t remaining = stat.size;
        bool ok = true;
        while (remaining > 0) {
            const zip_int64_t want = std::min<zip_int64_t>(remaining, static_cast<zip_int64_t>(buffer.size()));
            const zip_int64_t got = zip_fread(entry, buffer.data(), static_cast<zip_uint64_t>(want));
            if (got <= 0) {
                *error = "cannot unpack " + PathToUtf8(archivePath.filename()) + ": damaged archive entry '" + name + "'";
                ok = false;
                break;
            }
            if (std::fwrite(buffer.data(), 1, static_cast<size_t>(got), out) != static_cast<size_t>(got)) {
                *error = "cannot write " + PathToUtf8(target) + ": " + std::strerror(errno);
                ok = false;
                break;
            }
            remaining -= got;
        }
        std::fclose(out);
        zip_fclose(entry);
        if (!ok) {
            zip_close(archive);
            return false;
        }
        SetMode(target, mode);
    }
    zip_close(archive);
    return FinishStaging(staging, rootOut, error);
}

bool ReadGz(gzFile file, void* data, size_t size, size_t* gotOut, std::string* error) {
    size_t total = 0;
    while (total < size) {
        const unsigned chunk = static_cast<unsigned>(std::min<size_t>(size - total, 1u << 30));
        const int got = gzread(file, static_cast<char*>(data) + total, chunk);
        if (got < 0) {
            int code = 0;
            const char* message = gzerror(file, &code);
            *error = message != nullptr ? message : "gzip read error";
            return false;
        }
        if (got == 0) {
            break;
        }
        total += static_cast<size_t>(got);
    }
    if (gotOut != nullptr) {
        *gotOut = total;
    }
    return true;
}

bool SkipGz(gzFile file, size_t size, std::string* error) {
    char scratch[4096];
    while (size > 0) {
        const size_t want = std::min(size, sizeof(scratch));
        size_t got = 0;
        if (!ReadGz(file, scratch, want, &got, error)) {
            return false;
        }
        if (got != want) {
            *error = "truncated tar archive";
            return false;
        }
        size -= got;
    }
    return true;
}

bool ParseOctal(const char* field, size_t length, uint64_t* value, std::string* error) {
    size_t i = 0;
    while (i < length && (field[i] == ' ' || field[i] == '\0')) {
        ++i;
    }
    if (i == length) {
        *value = 0;
        return true;
    }
    uint64_t result = 0;
    bool any = false;
    for (; i < length && field[i] != '\0' && field[i] != ' '; ++i) {
        if (field[i] < '0' || field[i] > '7') {
            *error = "invalid number in tar header";
            return false;
        }
        result = (result << 3) + static_cast<uint64_t>(field[i] - '0');
        any = true;
    }
    if (!any) {
        *error = "invalid number in tar header";
        return false;
    }
    *value = result;
    return true;
}

std::string TarString(const char* field, size_t length) {
    size_t end = 0;
    while (end < length && field[end] != '\0') {
        ++end;
    }
    return std::string(field, end);
}

bool ReadTarData(gzFile file, uint64_t size, std::string* data, std::string* error) {
    if (size > 64u * 1024u * 1024u) {
        *error = "tar metadata is too large";
        return false;
    }
    data->resize(static_cast<size_t>(size));
    if (size > 0) {
        size_t got = 0;
        if (!ReadGz(file, data->data(), static_cast<size_t>(size), &got, error)) {
            return false;
        }
        if (got != size) {
            *error = "truncated tar archive";
            return false;
        }
    }
    const size_t padding = static_cast<size_t>((512 - (size % 512)) % 512);
    return SkipGz(file, padding, error);
}

bool ParsePaxPath(const std::string& data, std::string* path, std::string* error) {
    size_t offset = 0;
    while (offset < data.size()) {
        const size_t space = data.find(' ', offset);
        if (space == std::string::npos || space == offset) {
            *error = "invalid PAX header";
            return false;
        }
        size_t length = 0;
        for (size_t i = offset; i < space; ++i) {
            if (data[i] < '0' || data[i] > '9') {
                *error = "invalid PAX header";
                return false;
            }
            length = length * 10 + static_cast<size_t>(data[i] - '0');
            if (length > data.size()) {
                *error = "invalid PAX header";
                return false;
            }
        }
        if (length == 0 || offset + length > data.size()) {
            *error = "invalid PAX header";
            return false;
        }
        const size_t end = offset + length;
        const std::string record = data.substr(space + 1, end - space - 1);
        const size_t equals = record.find('=');
        if (equals == std::string::npos) {
            *error = "invalid PAX header";
            return false;
        }
        const std::string key = record.substr(0, equals);
        std::string value = record.substr(equals + 1);
        if (!value.empty() && value.back() == '\n') {
            value.pop_back();
        }
        if (key == "path") {
            *path = value;
        }
        offset = end;
    }
    return true;
}

bool ExtractTarGz(const fs::path& archivePath, const fs::path& staging, std::string* rootOut, std::string* error) {
#if defined(_WIN32)
    gzFile file = gzopen_w(archivePath.c_str(), "rb");
#else
    const std::string archiveText = PathToUtf8(archivePath);
    gzFile file = gzopen(archiveText.c_str(), "rb");
#endif
    if (file == nullptr) {
        *error = "cannot unpack " + PathToUtf8(archivePath.filename()) + ": cannot open archive";
        return false;
    }

    std::string nextName;
    std::string paxPath;
    std::vector<char> buffer(64 * 1024);
    bool ok = true;
    while (ok) {
        char header[512];
        size_t got = 0;
        if (!ReadGz(file, header, sizeof(header), &got, error)) {
            ok = false;
            break;
        }
        if (got == 0) {
            break;
        }
        if (got != sizeof(header)) {
            *error = "truncated tar archive";
            ok = false;
            break;
        }
        bool allZero = true;
        for (char c : header) {
            if (c != 0) {
                allZero = false;
                break;
            }
        }
        if (allZero) {
            break;
        }

        uint64_t expectedChecksum = 0;
        if (!ParseOctal(header + 148, 8, &expectedChecksum, error)) {
            ok = false;
            break;
        }
        uint64_t checksum = 0;
        for (size_t i = 0; i < sizeof(header); ++i) {
            checksum += (i >= 148 && i < 156) ? static_cast<unsigned char>(' ') : static_cast<unsigned char>(header[i]);
        }
        if (checksum != expectedChecksum) {
            *error = "tar header checksum mismatch";
            ok = false;
            break;
        }

        uint64_t mode = 0;
        uint64_t size = 0;
        if (!ParseOctal(header + 100, 8, &mode, error) || !ParseOctal(header + 124, 12, &size, error)) {
            ok = false;
            break;
        }
        if (size > 512u * 1024u * 1024u) {
            *error = "tar member is too large";
            ok = false;
            break;
        }
        const char type = header[156];
        const std::string name = TarString(header, 100);
        const std::string prefix = TarString(header + 345, 155);
        const std::string fullName = prefix.empty() ? name : prefix + "/" + name;

        if (type == 'x' || type == 'g') {
            std::string data;
            if (!ReadTarData(file, size, &data, error)) {
                ok = false;
                break;
            }
            if (type == 'x') {
                if (!ParsePaxPath(data, &paxPath, error)) {
                    ok = false;
                    break;
                }
            }
            continue;
        }
        if (type == 'L') {
            std::string data;
            if (!ReadTarData(file, size, &data, error)) {
                ok = false;
                break;
            }
            while (!data.empty() && data.back() == '\0') {
                data.pop_back();
            }
            nextName = data;
            continue;
        }
        if (type == 'K') {
            std::string ignored;
            if (!ReadTarData(file, size, &ignored, error)) {
                ok = false;
                break;
            }
            continue;
        }

        const std::string memberName = !nextName.empty() ? nextName : (!paxPath.empty() ? paxPath : fullName);
        nextName.clear();
        paxPath.clear();

        std::string relative;
        if (!SafeMemberPath(memberName, &relative, error)) {
            ok = false;
            break;
        }
        if (type == '5') {
            if (!SkipGz(file, static_cast<size_t>((512 - (size % 512)) % 512), error)) {
                ok = false;
                break;
            }
            continue;
        }
        if (type != '0' && type != '\0') {
            *error = "archive member is not a regular file: '" + memberName + "'";
            ok = false;
            break;
        }

        const fs::path target = staging / PathFromUtf8(relative);
        if (!EnsureParent(target, error)) {
            ok = false;
            break;
        }
        FILE* out = nullptr;
#if defined(_WIN32)
        out = _wfopen(target.c_str(), L"wb");
#else
        out = std::fopen(target.c_str(), "wb");
#endif
        if (out == nullptr) {
            *error = "cannot write " + PathToUtf8(target) + ": " + std::strerror(errno);
            ok = false;
            break;
        }
        uint64_t remaining = size;
        while (remaining > 0) {
            const size_t want = static_cast<size_t>(std::min<uint64_t>(remaining, buffer.size()));
            size_t read = 0;
            if (!ReadGz(file, buffer.data(), want, &read, error)) {
                ok = false;
                break;
            }
            if (read != want) {
                *error = "truncated tar archive";
                ok = false;
                break;
            }
            if (std::fwrite(buffer.data(), 1, read, out) != read) {
                *error = "cannot write " + PathToUtf8(target) + ": " + std::strerror(errno);
                ok = false;
                break;
            }
            remaining -= read;
        }
        std::fclose(out);
        if (!ok) {
            break;
        }
        const size_t padding = static_cast<size_t>((512 - (size % 512)) % 512);
        if (!SkipGz(file, padding, error)) {
            ok = false;
            break;
        }
        SetMode(target, static_cast<unsigned>(mode));
    }

    gzclose(file);
    if (!ok) {
        return false;
    }
    return FinishStaging(staging, rootOut, error);
}

} // namespace

bool ExtractArchive(const std::string& archivePath, const std::string& platform, const std::string& stagingDir,
                    std::string* rootOut, std::string* error) {
    std::error_code ec;
    fs::create_directories(PathFromUtf8(stagingDir), ec);
    if (ec) {
        *error = "cannot create unpack folder: " + ec.message();
        return false;
    }
    if (platform == "windows-x64") {
        return ExtractZip(PathFromUtf8(archivePath), PathFromUtf8(stagingDir), rootOut, error);
    }
    if (platform == "linux-x64") {
        return ExtractTarGz(PathFromUtf8(archivePath), PathFromUtf8(stagingDir), rootOut, error);
    }
    *error = "unknown platform '" + platform + "'";
    return false;
}

} // namespace CoopUpdate

#endif
