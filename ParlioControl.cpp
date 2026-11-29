#include "ParlioControl.h"

#include <arpa/inet.h>
#include <cerrno>
#include <cctype>
#include <chrono>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace parlio {

namespace {

const int kConnectTimeoutMs = 500;
const int kQueryTimeoutMs   = 300;     // ein Geraet mit Modi antwortet sofort
const int kSwitchTimeoutMs  = 6000;    // "mode raw" wartet bis zu 3 s auf das Ende einer DUC-Sitzung

long long nowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

// connect() mit Zeitlimit (nicht blockierend + poll), unabhaengig vom Verhalten von SO_SNDTIMEO
bool connectWithTimeout(int fd, const sockaddr_in& addr, int timeoutMs) {
    int flags = ::fcntl(fd, F_GETFL, 0);
    if (flags < 0 || ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) return false;
    int rc = ::connect(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr));
    if (rc != 0 && errno != EINPROGRESS) return false;
    if (rc != 0) {
        pollfd p = { fd, POLLOUT, 0 };
        if (::poll(&p, 1, timeoutMs) <= 0) return false;
        int err = 0; socklen_t len = sizeof(err);
        if (::getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) != 0 || err != 0) return false;
    }
    return ::fcntl(fd, F_SETFL, flags) == 0;
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// "mode raw" / "mode duc" -> Mode, sonst Mode::None
Mode parseModeReply(const std::string& text) {
    std::string t = lower(text);
    if (t.compare(0, 5, "mode ") != 0) return Mode::None;
    std::string arg = t.substr(5);
    while (!arg.empty() && std::isspace(static_cast<unsigned char>(arg.front()))) arg.erase(0, 1);
    if (arg.compare(0, 3, "duc") == 0) return Mode::Duc;
    if (arg.compare(0, 3, "raw") == 0) return Mode::Raw;
    return Mode::None;
}

const char* modeName(Mode m) { return m == Mode::Duc ? "duc" : "raw"; }

} // namespace

Reply request(const std::string& ip, int port, const std::string& command, int replyTimeoutMs) {
    Reply result;
    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return result;

    sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(port));
    if (::inet_pton(AF_INET, ip.c_str(), &addr.sin_addr) <= 0 || !connectWithTimeout(fd, addr, kConnectTimeoutMs)) {
        ::close(fd);
        return result;
    }
    result.reachable = true;

    if (::send(fd, command.c_str(), command.size(), MSG_NOSIGNAL) != static_cast<ssize_t>(command.size())) {
        ::close(fd);
        return result;
    }

    std::string received;
    const long long end = nowMs() + replyTimeoutMs;
    while (received.find('\n') == std::string::npos) {
        long long remaining = end - nowMs();
        if (remaining <= 0) break;
        pollfd p = { fd, POLLIN, 0 };
        if (::poll(&p, 1, static_cast<int>(remaining)) <= 0) break;
        char buf[256];
        ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
        if (n <= 0) break;                       // Gegenseite hat geschlossen
        received.append(buf, static_cast<size_t>(n));
    }
    ::close(fd);

    size_t nl = received.find('\n');
    std::string line = received.substr(0, nl);
    while (!line.empty() && (line.back() == '\r' || std::isspace(static_cast<unsigned char>(line.back())))) line.pop_back();
    result.text = line;
    return result;
}

bool query_mode(const std::string& ip, int port, Mode& mode) {
    Reply r = request(ip, port, "mode\n", kQueryTimeoutMs);
    mode = r.reachable ? parseModeReply(r.text) : Mode::None;
    return r.reachable;
}

bool switch_mode(const std::string& ip, int port, Mode wanted, std::string& error) {
    Reply r = request(ip, port, std::string("mode ") + modeName(wanted) + "\n", kSwitchTimeoutMs);
    if (!r.reachable) {
        error = "Steuerport " + ip + ":" + std::to_string(port) + " nicht erreichbar";
        return false;
    }
    if (parseModeReply(r.text) != wanted) {
        error = std::string("Das Geraet hat nicht auf den Modus '") + modeName(wanted) +
                "' umgeschaltet (Antwort: '" + r.text + "')";
        return false;
    }
    return true;
}

Plan prepare(const std::string& ip, int port, bool iqEngine, DucChoice choice) {
    Plan plan;
    const bool wantSoft = iqEngine && choice != DucChoice::Fpga;
    const bool mustSoft = iqEngine && choice == DucChoice::Soft;

    Mode mode = Mode::None;
    const bool reachable = query_mode(ip, port, mode);
    plan.before = mode;

    if (mode == Mode::None) {                    // keine Modi (smiSDR) oder kein Steuerport
        if (mustSoft) {
            plan.ok = false;
            plan.error = reachable
                ? "Soft-DUC verlangt, aber das Geraet kennt den Befehl 'mode' nicht (kein parlioSDR mit Soft-DUC)"
                : "Soft-DUC verlangt, aber der Steuerport " + ip + ":" + std::to_string(port) + " ist nicht erreichbar";
        }
        return plan;                             // sonst wie bisher: width/rate senden
    }

    const Mode wanted = wantSoft ? Mode::Duc : Mode::Raw;
    if (mode != wanted && !switch_mode(ip, port, wanted, plan.error)) {
        plan.ok = false;
        return plan;
    }
    plan.softDuc = (wanted == Mode::Duc);
    return plan;
}

} // namespace parlio
