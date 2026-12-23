// SPDX-License-Identifier: GPL-3.0-only
#include "wallet.hpp"
#include <cstring>
#include <fcntl.h>
#include <gelf.h>
#include <memory>
#include <regex.h>
#include <string>
#include <sys/stat.h>
#include <systemd/sd-json.h>
#include <unistd.h>
#include <vector>

namespace {
bool trusted(const struct stat &s)
{
    return S_ISREG(s.st_mode) && s.st_uid == 0 && !(s.st_mode & 0022)
        && s.st_nlink == 1 && s.st_size > 0;
}

// Read only the metadata. Never load the vendor module or start rpm in PAM.
bool checkNotes(Elf *elf)
{
    GElf_Ehdr header{};
    if (!gelf_getehdr(elf, &header) || gelf_getclass(elf) != ELFCLASS64
        || header.e_type != ET_DYN || header.e_machine != EM_X86_64)
        return false;
    bool found = false;
    for (auto *section = elf_nextscn(elf, nullptr); section; section = elf_nextscn(elf, section)) {
        GElf_Shdr sh{};
        if (!gelf_getshdr(section, &sh)) return false;
        if (sh.sh_type != SHT_NOTE) continue;
        if (sh.sh_flags & SHF_COMPRESSED) return false;
        auto *data = elf_getdata(section, nullptr);
        if (!data || !data->d_buf) return false;
        const auto *bytes = static_cast<const char *>(data->d_buf);
        for (size_t pos = 0; pos < data->d_size; ) {
            GElf_Nhdr note{};
            size_t name, desc;
            const size_t next = gelf_getnote(data, pos, &note, &name, &desc);
            if (next <= pos) return false;
            pos = next;
            if (note.n_type != NT_FDO_PACKAGING_METADATA || note.n_namesz != sizeof(ELF_NOTE_FDO)
                || memcmp(bytes + name, ELF_NOTE_FDO, sizeof(ELF_NOTE_FDO))) continue;
            if (found || !note.n_descsz || note.n_descsz > 4096) return false;
            std::string json(bytes + desc, note.n_descsz);
            while (!json.empty() && json.back() == '\0') json.pop_back();
            if (json.find('\0') != std::string::npos || !kesame::compatiblePackage(json.c_str())) return false;
            found = true;
        }
    }
    return found;
}
}

bool kesame::compatiblePackage(const char *json)
{
    sd_json_variant *raw = nullptr;
    if (sd_json_parse(json, SD_JSON_PARSE_MUST_BE_OBJECT, &raw, nullptr, nullptr) < 0) return false;
    std::unique_ptr<sd_json_variant, decltype(&sd_json_variant_unref)> object(raw, sd_json_variant_unref);
    auto field = [raw](const char *key) -> std::string {
        auto *v = sd_json_variant_by_key(raw, key);
        return v && sd_json_variant_is_string(v) ? sd_json_variant_string(v) : "";
    };
    if (field("type") != "rpm") return false;
    const auto package = field("name") + " " + field("version") + " " + field("architecture");
    regex_t expression{};
    if (regcomp(&expression, KESAME_WALLET_PATTERN, REG_EXTENDED | REG_NOSUB)) return false;
    const bool match = regexec(&expression, package.c_str(), 0, nullptr, 0) == 0;
    regfree(&expression);
    return match;
}

bool kesame::compatibleWallet()
{
    struct stat s{};
    if (lstat("/usr/bin/ksecretd", &s) || !trusted(s) || !(s.st_mode & S_IXOTH)) return false;
    int fd = open(KESAME_VENDOR_MODULE, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return false;
    std::vector<char> bytes;
    if (!fstat(fd, &s) && trusted(s) && s.st_size <= 1024 * 1024) bytes.resize(s.st_size);
    const bool readOk = !bytes.empty() && read(fd, bytes.data(), bytes.size()) == s.st_size;
    close(fd);
    if (!readOk || elf_version(EV_CURRENT) == EV_NONE) return false;
    std::unique_ptr<Elf, decltype(&elf_end)> elf(elf_memory(bytes.data(), bytes.size()), elf_end);
    return elf && checkNotes(elf.get());
}
