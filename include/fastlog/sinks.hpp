// fastlog - output sinks. All sink methods are called from the backend thread only,
// so sinks need no internal locking (MemorySink adds one so tests can read it safely).
// SPDX-License-Identifier: MIT
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace fastlog {

class Sink {
public:
    virtual ~Sink() = default;
    virtual void write(std::string_view line) = 0;  // one fully formatted line (ends with '\n')
    virtual void flush() {}
};

class ConsoleSink final : public Sink {
public:
    explicit ConsoleSink(bool use_stderr = false) : f_(use_stderr ? stderr : stdout) {}
    void write(std::string_view line) override { std::fwrite(line.data(), 1, line.size(), f_); }
    void flush() override { std::fflush(f_); }

private:
    std::FILE* f_;
};

// Buffered file sink (64 KiB stdio buffer => few syscalls).
class FileSink final : public Sink {
public:
    explicit FileSink(const std::string& path, bool truncate = false) {
        f_ = std::fopen(path.c_str(), truncate ? "wb" : "ab");
        if (!f_) throw std::runtime_error("fastlog: cannot open " + path);
        std::setvbuf(f_, nullptr, _IOFBF, 1 << 16);
    }
    ~FileSink() override { if (f_) std::fclose(f_); }
    FileSink(const FileSink&) = delete;
    FileSink& operator=(const FileSink&) = delete;

    void write(std::string_view line) override { std::fwrite(line.data(), 1, line.size(), f_); }
    void flush() override { std::fflush(f_); }

private:
    std::FILE* f_{};
};

// Rotates when the file would exceed max_bytes: app.log -> app.log.1 -> app.log.2 ...
class RotatingFileSink final : public Sink {
public:
    RotatingFileSink(std::string path, std::size_t max_bytes, std::size_t max_files)
        : path_(std::move(path)), max_bytes_(max_bytes), max_files_(max_files ? max_files : 1) {
        open(false);
    }
    ~RotatingFileSink() override { if (f_) std::fclose(f_); }
    RotatingFileSink(const RotatingFileSink&) = delete;
    RotatingFileSink& operator=(const RotatingFileSink&) = delete;

    void write(std::string_view line) override {
        if (size_ > 0 && size_ + line.size() > max_bytes_) rotate();
        std::fwrite(line.data(), 1, line.size(), f_);
        size_ += line.size();
    }
    void flush() override { std::fflush(f_); }

private:
    void open(bool truncate) {
        f_ = std::fopen(path_.c_str(), truncate ? "wb" : "ab");
        if (!f_) throw std::runtime_error("fastlog: cannot open " + path_);
        std::setvbuf(f_, nullptr, _IOFBF, 1 << 16);
        size_ = std::filesystem::exists(path_) ? std::filesystem::file_size(path_) : 0;
    }
    void rotate() {
        namespace fs = std::filesystem;
        std::fclose(f_);
        f_ = nullptr;
        std::error_code ec;
        fs::remove(path_ + "." + std::to_string(max_files_), ec);
        for (std::size_t i = max_files_; i > 1; --i)
            fs::rename(path_ + "." + std::to_string(i - 1), path_ + "." + std::to_string(i), ec);
        fs::rename(path_, path_ + ".1", ec);
        open(true);
    }

    std::string path_;
    std::size_t max_bytes_, max_files_;
    std::FILE* f_{};
    std::uintmax_t size_{};
};

// Keeps lines in memory. Handy for unit tests.
class MemorySink final : public Sink {
public:
    void write(std::string_view line) override {
        std::lock_guard<std::mutex> g(m_);
        lines_.emplace_back(line.substr(0, line.size() - (!line.empty() && line.back() == '\n')));
    }
    std::vector<std::string> lines() const {
        std::lock_guard<std::mutex> g(m_);
        return lines_;
    }
    void clear() {
        std::lock_guard<std::mutex> g(m_);
        lines_.clear();
    }

private:
    mutable std::mutex m_;
    std::vector<std::string> lines_;
};

// Discards everything. Used in benchmarks to measure the logging path without disk noise.
class NullSink final : public Sink {
public:
    void write(std::string_view) override {}
};

}  // namespace fastlog
