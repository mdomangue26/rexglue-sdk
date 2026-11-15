/**
 * @file        cmake/rexglue_ld_wrapper.cpp
 * @brief       Runs lld, then sorts the .eh_frame_hdr search table of what it wrote
 *
 * lld 21 writes the binary search table of .eh_frame_hdr out of order when large code model FDEs
 * (8 byte pc encodings) are mixed with the 4 byte ones of the startup objects: the unwinder's
 * binary search then misses functions, no catch handler is found and every thrown exception ends
 * in std::terminate. The table is sorted here after each link. A sorted table is left alone.
 *
 * REXGLUE_REAL_LD is the path of the real linker, compiled in by rexglue_link_flags.
 */

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include <sys/wait.h>
#include <unistd.h>

#ifndef REXGLUE_REAL_LD
#error "REXGLUE_REAL_LD must name the real linker"
#endif

namespace {

template <typename T>
bool Load(const std::vector<char>& data, size_t offset, T& out) {
  if (offset + sizeof(T) > data.size()) {
    return false;
  }
  std::memcpy(&out, data.data() + offset, sizeof(T));
  return true;
}

// Sorts the (initial location, FDE) pairs of .eh_frame_hdr by location. Little endian ELF64 only,
// the only format the large code model produces here.
bool SortEhFrameHdr(const std::string& path) {
  std::vector<char> data;
  {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
      return true;  // nothing written, nothing to do
    }
    data.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  }
  if (data.size() < 64 || std::memcmp(data.data(), "\x7f" "ELF", 4) != 0 || data[4] != 2 ||
      data[5] != 1) {
    return true;
  }
  uint64_t shoff = 0;
  uint16_t shentsize = 0, shnum = 0, shstrndx = 0;
  if (!Load(data, 0x28, shoff) || !Load(data, 0x3A, shentsize) || !Load(data, 0x3C, shnum) ||
      !Load(data, 0x3E, shstrndx) || shentsize < 64 || shstrndx >= shnum) {
    return true;
  }
  auto section = [&](uint16_t index, uint32_t& name, uint64_t& offset, uint64_t& size) {
    const size_t base = size_t(shoff) + size_t(index) * shentsize;
    return Load(data, base, name) && Load(data, base + 0x18, offset) &&
           Load(data, base + 0x20, size);
  };
  uint32_t strtab_name = 0;
  uint64_t strtab = 0, strtab_size = 0;
  if (!section(shstrndx, strtab_name, strtab, strtab_size)) {
    return true;
  }
  for (uint16_t i = 0; i < shnum; ++i) {
    uint32_t name = 0;
    uint64_t offset = 0, size = 0;
    if (!section(i, name, offset, size) || strtab + name >= data.size() ||
        std::strcmp(data.data() + strtab + name, ".eh_frame_hdr") != 0) {
      continue;
    }
    // version 1, eh_frame_ptr encoding, fde_count udata4, table datarel sdata4
    if (size < 12 || offset + size > data.size() || data[offset] != 1 ||
        uint8_t(data[offset + 2]) != 0x03 || uint8_t(data[offset + 3]) != 0x3B) {
      return true;
    }
    uint32_t count = 0;
    Load(data, offset + 8, count);
    if (12 + uint64_t(count) * 8 > size) {
      return true;
    }
    std::vector<std::pair<int32_t, int32_t>> table(count);
    std::memcpy(table.data(), data.data() + offset + 12, size_t(count) * 8);
    if (std::is_sorted(table.begin(), table.end())) {
      return true;
    }
    std::sort(table.begin(), table.end());
    std::fstream out(path, std::ios::binary | std::ios::in | std::ios::out);
    out.seekp(std::streamoff(offset + 12));
    out.write(reinterpret_cast<const char*>(table.data()), std::streamsize(size_t(count) * 8));
    if (!out) {
      std::fprintf(stderr, "rexglue-ld: could not rewrite .eh_frame_hdr of %s\n", path.c_str());
      return false;
    }
    return true;
  }
  return true;
}

// Splits a GNU style response file into arguments.
void ReadResponseFile(const std::string& path, std::vector<std::string>& out) {
  std::ifstream in(path, std::ios::binary);
  std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  std::string arg;
  bool have = false;
  char quote = 0;
  for (size_t i = 0; i < text.size(); ++i) {
    const char c = text[i];
    if (quote) {
      if (c == quote) {
        quote = 0;
      } else if (c == '\\' && i + 1 < text.size()) {
        arg += text[++i];
      } else {
        arg += c;
      }
    } else if (c == '\'' || c == '"') {
      quote = c;
      have = true;
    } else if (c == '\\' && i + 1 < text.size()) {
      arg += text[++i];
      have = true;
    } else if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
      if (have) {
        out.push_back(arg);
      }
      arg.clear();
      have = false;
    } else {
      arg += c;
      have = true;
    }
  }
  if (have) {
    out.push_back(arg);
  }
}

std::string FindOutput(int argc, char** argv) {
  std::vector<std::string> args;
  for (int i = 1; i < argc; ++i) {
    if (argv[i][0] == '@') {
      ReadResponseFile(argv[i] + 1, args);
    } else {
      args.emplace_back(argv[i]);
    }
  }
  std::string output = "a.out";
  for (size_t i = 0; i < args.size(); ++i) {
    const std::string& arg = args[i];
    if ((arg == "-o" || arg == "--output") && i + 1 < args.size()) {
      output = args[++i];
    } else if (arg.starts_with("--output=")) {
      output = arg.substr(9);
    } else if (arg.starts_with("-o") && arg.size() > 2) {
      output = arg.substr(2);
    }
  }
  return output;
}

}  // namespace

int main(int argc, char** argv) {
  std::vector<char*> args(argv, argv + argc);
  std::string real_ld = REXGLUE_REAL_LD;
  args[0] = real_ld.data();
  args.push_back(nullptr);
  const pid_t child = fork();
  if (child < 0) {
    std::perror("rexglue-ld: fork");
    return 1;
  }
  if (child == 0) {
    execv(real_ld.c_str(), args.data());
    std::fprintf(stderr, "rexglue-ld: cannot run %s: %s\n", real_ld.c_str(), std::strerror(errno));
    _exit(127);
  }
  int status = 0;
  while (waitpid(child, &status, 0) < 0 && errno == EINTR) {
  }
  if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
    return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
  }
  return SortEhFrameHdr(FindOutput(argc, argv)) ? 0 : 1;
}
