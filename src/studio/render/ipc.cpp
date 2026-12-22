#include "lettering.hpp"
#include "ipc.hpp"
#include "../../io/cel/render_input.hpp"
#include <algorithm>
#include <cerrno>
#include <system_error>
#include <random>
#include <utility>
#include "../process/memory.hpp"
#include "../process/channel.hpp"
#ifndef _WIN32
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#endif
namespace retas::studio::ipc {
namespace {
using namespace transport;
struct Mapping {
    Handle handle;
    std::span<std::uint8_t> memory;
    Mapping(const Mapping&) = delete;
    Mapping& operator=(const Mapping&) = delete;
    explicit Mapping(std::size_t length, Native received = invalid) : handle(received) {
        if (!length || length > capacity::bytes)
            throw std::length_error("Invalid mapping size");
#ifdef _WIN32
        if (received == invalid) {
            handle.reset(CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, DWORD(length >> 32),
                                            DWORD(length), nullptr));
            if (!handle.get())
                fail("Create render memory");
        }
        auto* ptr = MapViewOfFile(handle.get(), FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, length);
        if (!ptr)
            fail("Map render memory");
#else
        if (received == invalid) {
            // Exclusive creation followed by immediate unlink. Only the two
            // endpoints holding descriptors can access the mapping.
            std::random_device random;
            for (;;) {
                auto name = "/retas-" + std::to_string((std::uint64_t(random()) << 32) | random());
                int fd = shm_open(name.c_str(), O_CREAT | O_EXCL | O_RDWR, 0600);
                if (fd < 0 && errno == EEXIST)
                    continue;
                if (fd < 0)
                    fail("Create render memory");
                handle.reset(fd);
                if (shm_unlink(name.c_str()))
                    fail("Unlink render memory");
                break;
            }
            if (ftruncate(handle.get(), off_t(length)))
                fail("Size render memory");
#ifndef __APPLE__
            // A sparse tmpfs mapping can otherwise SIGBUS the editor on write.
            int err = posix_fallocate(handle.get(), 0, off_t(length));
            if (err)
                throw std::system_error(err, std::generic_category(), "Reserve render memory");
#endif
        } else {
            struct stat st{};
            if (fstat(received, &st) < 0)
                fail("Check render memory");
            if (st.st_size < 0 || std::uint64_t(st.st_size) < length)
                throw std::length_error("Truncated mapping");
        }
        auto* ptr = mmap(nullptr, length, PROT_READ | PROT_WRITE, MAP_SHARED, handle.get(), 0);
        if (ptr == MAP_FAILED)
            fail("Map render memory");
#endif
        memory = {static_cast<std::uint8_t*>(ptr), length};
    }
    ~Mapping() {
#ifdef _WIN32
        UnmapViewOfFile(memory.data());
#else
        munmap(memory.data(), memory.size());
#endif
    }
};
#ifdef _WIN32
struct Transfer {
    std::uint64_t size;
    std::uintptr_t handle;
};
void send_all(HANDLE out, const void* data, DWORD count) {
    DWORD sent{};
    if (!WriteFile(out, data, count, &sent, nullptr) || sent != count)
        fail("Write render channel");
}
bool receive(HANDLE in, void* data, DWORD count) {
    DWORD got{};
    if (!ReadFile(in, data, count, &got, nullptr)) {
        if (GetLastError() == ERROR_BROKEN_PIPE)
            return false;
        fail("Read render channel");
    }
    if (got != count)
        throw std::runtime_error("Short worker message");
    return true;
}
#else
struct Message {
    std::uint64_t size{};
    iovec vec{&size, sizeof(size)};
    alignas(cmsghdr) unsigned char ancillary[CMSG_SPACE(sizeof(int))]{};
    msghdr header{};
    Message() {
        header.msg_iov = &vec;
        header.msg_iovlen = 1;
        header.msg_control = ancillary;
        header.msg_controllen = sizeof(ancillary);
    }
    void send(int connection, Mapping& block) {
        size = block.memory.size();
        auto* c = CMSG_FIRSTHDR(&header);
        c->cmsg_level = SOL_SOCKET;
        c->cmsg_type = SCM_RIGHTS;
        c->cmsg_len = CMSG_LEN(sizeof(int));
        const auto fd = block.handle.get();
        std::memcpy(CMSG_DATA(c), &fd, sizeof(fd));
        const auto n = retry([&] { return sendmsg(connection, &header, send_flags); });
        if (n < 0)
            fail("Send render handle");
        if (std::size_t(n) != sizeof(size))
            throw std::runtime_error("Short render request");
    }
    int receive() {
        const auto n = retry([&] { return recvmsg(channel, &header, MSG_WAITALL); });
        if (n < 0)
            fail("Receive render handle");
        if (!n)
            return invalid;
        auto* c = CMSG_FIRSTHDR(&header);
        if (n != sizeof(size) || !c || (header.msg_flags & MSG_CTRUNC) || c->cmsg_type != SCM_RIGHTS ||
            c->cmsg_level != SOL_SOCKET || c->cmsg_len != CMSG_LEN(sizeof(int)))
            throw std::runtime_error("Malformed render handle");
        int fd;
        std::memcpy(&fd, CMSG_DATA(c), sizeof(fd));
        return fd;
    }
};
#endif
}  // namespace

struct Child::Impl : transport::Process {
#ifdef _WIN32
    RenderProcessMemory usage{GetProcessId(process.get())};
#else
    RenderProcessMemory usage{std::uint64_t(pid)};
#endif
    explicit Impl(const std::filesystem::path& program) : Process(program, transport::Role::Render) {}
#ifdef _WIN32
    void exchange(Mapping& block) {
        HANDLE copy{};
        if (!DuplicateHandle(GetCurrentProcess(), block.handle.get(), process.get(), &copy, 0, FALSE,
                             DUPLICATE_SAME_ACCESS))
            fail("Transfer render memory");
        const Transfer t{block.memory.size(), reinterpret_cast<std::uintptr_t>(copy)};
        send_all(request.get(), &t, sizeof(t));
        char ack{};
        if (!receive(response.get(), &ack, 1) || ack != 'R')
            throw std::runtime_error("Renderer disconnected");
    }
#else
    void exchange(Mapping& block) {
        Message{}.send(socket.get(), block);
        char ack{};
        if (retry([&] { return recv(socket.get(), &ack, 1, 0); }) != 1 || ack != 'R')
            throw std::runtime_error("Renderer disconnected");
    }
#endif
};
Child::Child(const std::filesystem::path& path) : impl_(std::make_unique<Impl>(path)) {
}
Child::~Child() = default;
void Child::interrupt() noexcept {
    impl_->interrupt();
}
Result Child::render(const RenderKey& key, const DocumentData& doc, unsigned threads) {
    Header h;
    h.id = key.drawing.id;
    h.generation = key.drawing.generation;
    h.x = key.region.x;
    h.y = key.region.y;
    h.width = key.region.width;
    h.height = key.region.height;
    h.minimum_width = key.minimum_width;
    h.antialias = key.antialias;
    h.motion_check = !key.motion_check ? Editing : key.motion_show_shadow ? MotionWithShadow : Motion;
    h.threads = threads;
    if (std::int64_t(h.x) + h.width > doc.base.width() || std::int64_t(h.y) + h.height > doc.base.height())
        throw std::invalid_argument("Region exceeds drawing");
    auto display = lettering::worker_copy(doc);
    auto snapshot = encode_render_input(display ? *display : doc);
    h.input_size = snapshot.size();
    Mapping m(bytes(h));
    std::memcpy(m.memory.data(), &h, sizeof(h));
    std::memcpy(m.memory.data() + sizeof(h), snapshot.data(), snapshot.size());
    Bytes{}.swap(snapshot);
    impl_->exchange(m);
    Header reply;
    std::memcpy(&reply, m.memory.data(), sizeof(reply));
    h.status = reply.status;
    h.message_size = reply.message_size;
    h.has_background = reply.has_background;
    h.background = reply.background;
    if (h.has_background > 1 || std::memcmp(&h, &reply, sizeof(h)) || h.message_size > m.memory.size() - sizeof(h))
        throw std::runtime_error("Renderer response does not match the outstanding request");
    Result result;
    result.key = key;
    if (h.status == Status::Failed && h.message_size) {
        result.error.assign(reinterpret_cast<const char*>(m.memory.data() + sizeof(h)), h.message_size);
    } else if (h.status == Status::Complete && !h.message_size) {
        if (reply.has_background)
            result.background = reply.background;
        auto output = m.memory.subspan(sizeof(h) + h.input_size);
        if (key.thumbnail)
            result.thumbnail = reduce(output, h.width, h.height, result.background, *key.thumbnail);
        if (key.thumbnail && key.thumbnail->retain_sparse)
            result.sparse = SparsePreview::pack(output);
        if (!key.thumbnail || !key.thumbnail->only) {
            result.pixels.resize(area(h));
            std::memcpy(result.pixels.data(), output.data(), output.size());
        }
    } else
        throw std::runtime_error("Incomplete render response");
    return result;
}
int serve() {
#ifdef _WIN32
    Transfer t;
    while (receive(GetStdHandle(STD_INPUT_HANDLE), &t, sizeof(t))) {
        Mapping block(t.size, reinterpret_cast<HANDLE>(t.handle));
        process(block.memory);
        send_all(GetStdHandle(STD_OUTPUT_HANDLE), "R", 1);
    }
#else
    no_signal(channel);
    for (;;) {
        Message msg;
        int fd = msg.receive();
        if (fd == invalid)
            break;
        Mapping block(msg.size, fd);
        process(block.memory);
        if (retry([&] { return ::send(channel, "R", 1, send_flags); }) != 1)
            return 1;
    }
#endif
    return 0;
}
}  // namespace retas::studio::ipc
