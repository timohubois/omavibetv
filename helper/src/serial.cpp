#include "usb.hpp"
#include "stock_extract.hpp"

#include <esp_loader.h>
#include <esp_loader_stubs.h>
#include <linux_port.h>
#include <protocol.h> // v2.2.0 internal stub command, see setRate
#include <chrono>
#include <csignal>
#include <exception>
#include <fstream>
#include <fcntl.h>
#include <poll.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>

namespace tv {
using namespace std::chrono;
namespace {
bool is_ch340(const fs::path& port) {
    if (port.parent_path() != "/dev" || !port.filename().string().starts_with("ttyUSB"))
        return false;
    std::error_code ec;
    auto parent = fs::canonical(fs::path("/sys/class/tty") / port.filename() / "device", ec);
    if (ec)
        return false;
    for (; parent != parent.root_path(); parent = parent.parent_path()) {
        std::string vendor, product;
        if (std::ifstream(parent / "idVendor") >> vendor &&
            std::ifstream(parent / "idProduct") >> product)
            return vendor == "1a86" && product == "7523";
    }
    return false;
}

// Delay normal termination during the RAM stub session until the board has
// reset. After erase starts, finish verification even if the UI exits.
struct ResetWindow {
    sigset_t blocked{}, saved{};
    ResetWindow() {
        sigemptyset(&blocked);
        for (int signal : {SIGHUP, SIGINT, SIGTERM})
            sigaddset(&blocked, signal);
        require(sigprocmask(SIG_BLOCK, &blocked, &saved) == 0, "signal_setup_failed");
    }
    ~ResetWindow() { sigprocmask(SIG_SETMASK, &saved, nullptr); }
    static void check() {
        sigset_t pending{};
        require(sigpending(&pending) == 0, "signal_check_failed");
        for (int signal : {SIGHUP, SIGINT, SIGTERM})
            require(!sigismember(&pending, signal), "cancelled");
    }
};

struct SerialGuard {
    int fd;
    termios saved{};
    bool restore = false, exclusive = false;
    ~SerialGuard() {
        if (restore)
            tcsetattr(fd, TCSANOW, &saved);
        if (exclusive)
            ioctl(fd, TIOCNXCL);
        if (fd >= 0)
            close(fd);
    }
};

Json requestReply(int fd, const Json& message, bool handshake) {
    const std::string request = message.dump() + "\n";
    require(request.size() <= 512 && tcflush(fd, TCIFLUSH) == 0, "no_matching_hello");
    // A clean first boot may take longer than a normal restart.
    std::string data;
    auto nextRequest = steady_clock::now();
    const auto deadline = nextRequest + (handshake ? 10s : 2s);
    while (steady_clock::now() < deadline) {
        if (steady_clock::now() >= nextRequest) {
            require(write(fd, request.data(), request.size()) == ssize_t(request.size()),
                    "no_matching_hello");
            nextRequest = steady_clock::now() + 2s;
        }
        pollfd p{fd, POLLIN, 0};
        int ready = poll(&p, 1, 200);
        if (!ready || (ready < 0 && errno == EINTR))
            continue;
        if (ready < 0 || p.revents & (POLLERR | POLLHUP | POLLNVAL))
            throw Error("no_matching_hello");
        char buf[2048];
        const auto n = read(fd, buf, sizeof(buf));
        if (n <= 0 || data.size() + n > 32768)
            throw Error("no_matching_hello");
        data.append(buf, n);
        for (auto end = data.find('\n'); end != data.npos; end = data.find('\n')) {
            auto line = data.substr(0, end);
            data.erase(0, end + 1);
            const auto start = line.find('{');
            if (start == line.npos)
                continue;
            const auto msg = nlohmann::json::parse(line.substr(start), nullptr, false);
            if (!handshake && msg.is_object() && msg.value("kind", "") == "error" &&
                msg.value("code", "") == "wifi_storage_failed")
                throw Error("wifi_storage_failed");
            if (msg.is_object() && msg.contains("kind") &&
                msg.at("kind") == (handshake ? "hello" : "applied"))
                return msg;
        }
    }
    throw Error("no_matching_hello");
}

Json hello(int fd) {
    int bits = TIOCM_DTR | TIOCM_RTS;
    require(ioctl(fd, TIOCMBIC, &bits) == 0, "no_matching_hello");
    usleep(1500000);
    return requestReply(fd, {{"kind", "request"}, {"op", "hello"}}, true);
}

const esp_stub_t* only_8266(esp_loader_t*, target_chip_t chip, void*) {
    return chip == ESP8266_CHIP ? &esp_stub_esp8266 : nullptr;
}

void transfer(esp_loader_error_t result, const char* code) {
    if (result != ESP_LOADER_SUCCESS)
        throw TransferError(code);
}

// v2.2.0 rejects ESP8266 through the public baud API, even after the
// RAM stub starts. Do not send this command to the ROM itself.
void setRate(esp_loader_t& loader, esp_loader_port_t& port, int fd, unsigned rate) {
    if (rate == bootRate)
        return;
    port.ops->start_timer(&port, 1000);
    transfer(loader_change_baudrate_cmd(&loader, rate, bootRate), "stub_baud_failed");
    port.ops->delay_ms(&port, 25);
    transfer(port.ops->change_transmission_rate(&port, rate), "host_baud_failed");
    port.ops->delay_ms(&port, 50);
    if (tcflush(fd, TCIFLUSH) != 0)
        throw TransferError("flush_failed");
}

std::string connect(esp_loader_t& loader, esp_loader_port_t& port, int fd, unsigned rate) {
    esp_loader_connect_args_t args = ESP_LOADER_CONNECT_DEFAULT();
    require(esp_loader_connect_with_stub_provider(&loader, &args, only_8266, nullptr) ==
                    ESP_LOADER_SUCCESS &&
                esp_loader_get_target(&loader) == ESP8266_CHIP,
            "loader_failed");
    uint32_t capacity = 0;
    require(esp_loader_flash_detect_size(&loader, &capacity) == ESP_LOADER_SUCCESS &&
                capacity == flashSize,
            "unsupported_flash");
    auto otp = [&](uint32_t address) {
        uint32_t value = 0;
        require(esp_loader_read_register(&loader, address, &value) == ESP_LOADER_SUCCESS,
                "device_identity_failed");
        return value;
    };
    auto id = verifiedDeviceId(otp);
    setRate(loader, port, fd, rate);
    return id;
}

// TIOCEXCL only prevents new opens. Also reject an existing open tty
// visible through /proc (including a companion that doesn't use flock).
void checkIdle(int fd) {
    struct stat tty{};
    require(fstat(fd, &tty) == 0 && S_ISCHR(tty.st_mode), "invalid_port");
    std::error_code ec;
    for (const auto& proc : fs::directory_iterator("/proc")) {
        auto pid = proc.path().filename().string();
        if (pid.find_first_not_of("0123456789") != pid.npos || pid == std::to_string(getpid()))
            continue;
        fs::directory_iterator fds(proc.path() / "fd", ec);
        for (; !ec && fds != fs::directory_iterator(); fds.increment(ec)) {
            struct stat other{};
            if (stat(fds->path().c_str(), &other) == 0 && S_ISCHR(other.st_mode))
                require(tty.st_rdev != other.st_rdev, "port_busy");
        }
    }
}
} // namespace

Json detect() {
    Json candidates = Json::array();
    for (const auto& entry : fs::directory_iterator("/dev"))
        if (is_ch340(entry.path()))
            candidates.push_back(entry.path().string());
    return candidates;
}

void checkCancellation() {
    ResetWindow::check();
}

// The stub's range checksum detects accidental changes, not malicious tampering.
static std::array<unsigned char, 16> stubChecksum(esp_loader_t& loader, uint32_t offset,
                                                 uint32_t size, const char* unavailable,
                                                 const char* failure) {
    // ROM replies are larger than the stub's binary digest buffer.
    require(loader._stub_running, unavailable);
    std::array<unsigned char, MD5_SIZE_STUB> result{};
    loader._port->ops->start_timer(loader._port, 2000);
    transfer(loader_md5_cmd(&loader, offset, size, result.data()), failure);
    return result;
}

// Only the checksum is transferred, never the retained Wi-Fi sector.
std::array<unsigned char, 16> checksumSector(esp_loader_t& loader, uint32_t offset) {
    return stubChecksum(loader, offset, 4096, "profile_check_unavailable", "profile_check_failed");
}

std::array<unsigned char, 16> stock::assetChecksum(esp_loader_t& loader, uint32_t offset,
                                                  uint32_t size) {
    return stubChecksum(loader, offset, size, "stock_assets_unavailable", "read_failed");
}

void withSession(const fs::path& portPath, unsigned rate, bool resume,
                 const std::function<void(Session&)>& action) {
    std::error_code ec;
    const auto path = fs::canonical(portPath, ec);
    require(!ec && is_ch340(path), "invalid_port");
    ResetWindow window;
    SerialGuard guard{open(path.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW)};
    require(guard.fd >= 0, errno == EACCES ? "permission_denied" : "port_unavailable");
    require(flock(guard.fd, LOCK_EX | LOCK_NB) == 0, "port_busy");
    checkIdle(guard.fd);
    require(tcgetattr(guard.fd, &guard.saved) == 0, "port_unavailable");
    guard.restore = true;
    const std::string device = "/proc/self/fd/" + std::to_string(guard.fd);
    linux_port_t port{};
    port.port.ops = &linux_uart_ops;
    port.device = device.c_str();
    port.baudrate = bootRate;
    port.gpio_mode = LINUX_GPIO_DTR_RTS;
    esp_loader_t loader{};
    require(esp_loader_init_serial(&loader, &port.port) == ESP_LOADER_SUCCESS, "uart_init_failed");
    struct LoaderGuard {
        esp_loader_t& loader;
        ~LoaderGuard() { esp_loader_deinit(&loader); }
    } cleanup{loader};
    guard.exclusive = ioctl(guard.fd, TIOCEXCL) == 0;
    require(guard.exclusive, "port_busy");
    checkIdle(guard.fd);
    // A receipt authorizes only the stock recovery path to skip a broken app.
    const auto first = resume ? Json(nullptr) : hello(guard.fd);
    const auto source = resume ? Firmware::StockProbe : identifyHello(first);

    ResetWindow::check();
    Session session{loader,
                    {},
                    [&]() {
                        bool ok = port.port.ops->change_transmission_rate(&port.port, bootRate) ==
                                  ESP_LOADER_SUCCESS;
                        esp_loader_reset_target(&loader);
                        require(ok, "reset_unconfirmed");
                        try {
                            auto boot = hello(guard.fd);
                            if (!resume && !session.destructive && source == Firmware::StockProbe)
                                require(boot.contains("firmware") && boot.at("firmware") == first.at("firmware"),
                                        "reset_unconfirmed");
                            return boot;
                        } catch (const Error&) {
                            throw Error("reset_unconfirmed");
                        }
                    },
                    source,
                    [&](const Json& msg) { return requestReply(guard.fd, msg, false); }};
    std::exception_ptr failure;
    try {
        session.id = connect(loader, port.port, guard.fd, rate);
        if (!resume && source == Firmware::StockProbe) {
            session.stockVersion = first.at("firmware").get<std::string>();
        }
        ResetWindow::check();
        action(session);
    } catch (...) {
        failure = std::current_exception();
    }
    // Never reset a second time after applying volatile settings. Destructive
    // sessions reboot only after the two complete readbacks.
    if (!resume && !session.destructive && !session.restarted)
        validateBoard(session.restart(), source);
    if (failure)
        std::rethrow_exception(failure);
}
} // namespace tv
