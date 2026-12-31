#include "ParlioDiscovery.h"
#include "ParlioControl.h"

#include <algorithm>
#include <arpa/inet.h>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <ifaddrs.h>
#include <map>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace parlio {

namespace {

const char* const kService   = "_parliosdr._tcp.local";
const char* const kGroup     = "224.0.0.251";
const uint16_t    kMdnsPort  = 5353;

enum : uint16_t { TYPE_A = 1, TYPE_PTR = 12, TYPE_SRV = 33 };

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// PTR-Anfrage fuer den Dienst
std::vector<uint8_t> buildQuery() {
    std::vector<uint8_t> q = { 0,0, 0,0, 0,1, 0,0, 0,0, 0,0 };   // Header: genau eine Frage
    std::string name = kService;
    size_t start = 0;
    while (start < name.size()) {
        size_t dot = name.find('.', start);
        if (dot == std::string::npos) dot = name.size();
        q.push_back(static_cast<uint8_t>(dot - start));
        q.insert(q.end(), name.begin() + start, name.begin() + dot);
        start = dot + 1;
    }
    q.insert(q.end(), { 0, 0, TYPE_PTR, 0, 1 });                 // Ende, Typ PTR, Klasse IN
    return q;
}

// Alle Lesezugriffe sind geprueft: die Pakete kommen ungeprueft aus dem Netz.
uint16_t be16(const uint8_t* p) { return static_cast<uint16_t>((p[0] << 8) | p[1]); }

// Liest einen (ggf. komprimierten) DNS-Namen; pos steht danach hinter dem Namen.
bool readName(const uint8_t* pkt, size_t len, size_t& pos, std::string& out) {
    out.clear();
    size_t p = pos;
    bool jumped = false;
    for (int steps = 0; steps < 128; ++steps) {                  // Schutz gegen Zeigerschleifen
        if (p >= len) return false;
        uint8_t n = pkt[p];
        if (n == 0) {
            if (!jumped) pos = p + 1;
            return true;
        }
        if ((n & 0xC0) == 0xC0) {                                // Kompressionszeiger
            if (p + 1 >= len) return false;
            if (!jumped) pos = p + 2;
            jumped = true;
            p = static_cast<size_t>((n & 0x3F) << 8 | pkt[p + 1]);
            continue;
        }
        if ((n & 0xC0) != 0 || p + 1 + n > len || out.size() + n > 255) return false;
        if (!out.empty()) out += '.';
        out.append(reinterpret_cast<const char*>(pkt + p + 1), n);
        p += 1 + n;
    }
    return false;
}

struct Instance { std::string name, host; int port = 5000; std::vector<std::string> senders; };

struct Records {
    std::map<std::string, Instance> instances;                   // Schluessel: Name in Kleinschrift
    std::map<std::string, std::vector<std::string>> hosts;       // Host -> IPv4-Adressen
};

void addUnique(std::vector<std::string>& v, const std::string& s) {
    if (std::find(v.begin(), v.end(), s) == v.end()) v.push_back(s);
}

void parsePacket(const uint8_t* pkt, size_t len, const std::string& sender, Records& rec) {
    if (len < 12 || !(pkt[2] & 0x80)) return;                    // nur Antworten
    const int questions = be16(pkt + 4);
    const int records = be16(pkt + 6) + be16(pkt + 8) + be16(pkt + 10);
    size_t pos = 12;
    std::string name, target;
    for (int i = 0; i < questions; ++i) {
        if (!readName(pkt, len, pos, name) || pos + 4 > len) return;
        pos += 4;
    }
    const std::string suffix = std::string(".") + kService;
    for (int i = 0; i < records; ++i) {
        if (!readName(pkt, len, pos, name) || pos + 10 > len) return;
        const uint16_t type = be16(pkt + pos);
        const uint32_t ttl = (static_cast<uint32_t>(be16(pkt + pos + 4)) << 16) | be16(pkt + pos + 6);
        const uint16_t rdlen = be16(pkt + pos + 8);
        pos += 10;
        if (pos + rdlen > len) return;
        const size_t next = pos + rdlen;
        const std::string key = lower(name);
        if (ttl != 0) {                                          // TTL 0 = Abmeldung
            if (type == TYPE_PTR && key == kService) {
                size_t p = pos;
                if (readName(pkt, len, p, target)) {
                    const std::string t = lower(target);
                    if (t.size() > suffix.size() &&
                        t.compare(t.size() - suffix.size(), suffix.size(), suffix) == 0) {
                        Instance& in = rec.instances[t];
                        in.name = target.substr(0, target.size() - suffix.size());
                        addUnique(in.senders, sender);
                    }
                }
            } else if (type == TYPE_SRV && rdlen > 6 && key.size() > suffix.size() &&
                       key.compare(key.size() - suffix.size(), suffix.size(), suffix) == 0) {
                size_t p = pos + 6;
                if (readName(pkt, len, p, target)) {
                    Instance& in = rec.instances[key];
                    if (in.name.empty()) in.name = name.substr(0, name.size() - suffix.size());
                    in.port = be16(pkt + pos + 4);
                    in.host = lower(target);
                    addUnique(in.senders, sender);
                }
            } else if (type == TYPE_A && rdlen == 4) {
                char ip[INET_ADDRSTRLEN];
                if (::inet_ntop(AF_INET, pkt + pos, ip, sizeof(ip))) addUnique(rec.hosts[key], ip);
            }
        }
        pos = next;
    }
}

// IPv4-Adressen aller aktiven, multicastfaehigen Schnittstellen
std::vector<in_addr> localInterfaces() {
    std::vector<in_addr> out;
    ifaddrs* list = nullptr;
    if (::getifaddrs(&list) != 0) return out;
    for (ifaddrs* i = list; i; i = i->ifa_next) {
        if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET) continue;
        if (!(i->ifa_flags & IFF_UP) || !(i->ifa_flags & IFF_MULTICAST) || (i->ifa_flags & IFF_LOOPBACK)) continue;
        out.push_back(reinterpret_cast<sockaddr_in*>(i->ifa_addr)->sin_addr);
    }
    ::freeifaddrs(list);
    return out;
}

// Socket an (addr, port); -1 bei Fehler
int openSocket(in_addr addr, uint16_t port) {
    int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -1;
    int one = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
#ifdef SO_REUSEPORT
    if (port != 0) ::setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &one, sizeof(one));
#endif
    unsigned char ttl = 255;
    ::setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl));
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_port = htons(port);
    local.sin_addr = addr;
    if (::bind(fd, reinterpret_cast<sockaddr*>(&local), sizeof(local)) != 0) { ::close(fd); return -1; }
    return fd;
}

long long nowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

} // namespace

std::vector<Device> discover(int waitMs) {
    const std::vector<in_addr> ifaces = localInterfaces();
    sockaddr_in group{};
    group.sin_family = AF_INET;
    group.sin_port = htons(kMdnsPort);
    ::inet_pton(AF_INET, kGroup, &group.sin_addr);

    // Zwei Wege, weil je nach Rechner nur einer durchkommt:
    //  - je Schnittstelle ein freier Port: das Board antwortet direkt per Unicast
    //    (funktioniert auch, wenn Port 5353 nicht mitbenutzt werden kann)
    //  - gemeinsamer Port 5353: Antwort per Multicast (laesst sich in Firewalls leicht freigeben)
    std::vector<pollfd> fds;
    std::vector<std::pair<int, in_addr>> senders;                // (Socket, Schnittstelle)
    in_addr any{}; any.s_addr = htonl(INADDR_ANY);
    const int shared = openSocket(any, kMdnsPort);
    if (shared >= 0) fds.push_back({ shared, POLLIN, 0 });
    for (const in_addr& a : ifaces) {
        const int fd = openSocket(a, 0);
        if (fd >= 0) { fds.push_back({ fd, POLLIN, 0 }); senders.push_back({ fd, a }); }
        if (shared >= 0) {
            ip_mreq m{};
            m.imr_multiaddr = group.sin_addr;
            m.imr_interface = a;
            ::setsockopt(shared, IPPROTO_IP, IP_ADD_MEMBERSHIP, &m, sizeof(m));
            senders.push_back({ shared, a });
        }
    }

    const std::vector<uint8_t> query = buildQuery();
    Records rec;
    const long long start = nowMs(), end = start + waitMs;
    const long long sendAt[] = { 0, 400, 1100 };                 // UDP kann verloren gehen
    size_t sent = 0;
    while (!fds.empty()) {
        const long long now = nowMs();
        if (now >= end) break;
        if (sent < 3 && now - start >= sendAt[sent]) {
            for (const auto& s : senders) {
                ::setsockopt(s.first, IPPROTO_IP, IP_MULTICAST_IF, &s.second, sizeof(s.second));
                ::sendto(s.first, query.data(), query.size(), 0,
                         reinterpret_cast<const sockaddr*>(&group), sizeof(group));
            }
            ++sent;
        }
        if (::poll(fds.data(), fds.size(), 50) <= 0) continue;
        for (const pollfd& p : fds) {
            if (!(p.revents & POLLIN)) continue;
            uint8_t buf[9000];
            sockaddr_in from{};
            socklen_t fromLen = sizeof(from);
            const ssize_t n = ::recvfrom(p.fd, buf, sizeof(buf), 0, reinterpret_cast<sockaddr*>(&from), &fromLen);
            char ip[INET_ADDRSTRLEN];
            if (n > 0 && ::inet_ntop(AF_INET, &from.sin_addr, ip, sizeof(ip)))
                parsePacket(buf, static_cast<size_t>(n), ip, rec);
        }
    }
    for (const pollfd& p : fds) ::close(p.fd);

    std::vector<Device> devices;
    for (auto& entry : rec.instances) {                          // map: bereits nach Namen sortiert
        const Instance& in = entry.second;
        Device d;
        d.name = in.name;
        d.controlPort = in.port;
        d.ips = in.senders;
        for (const std::string& ip : rec.hosts[in.host]) addUnique(d.ips, ip);
        if (!d.ips.empty()) devices.push_back(d);
    }
    return devices;
}

bool find_first(std::string& ip, std::string& name, int waitMs) {
    for (const Device& d : discover(waitMs)) {
        for (const std::string& candidate : d.ips) {
            Mode mode;
            if (query_mode(candidate, d.controlPort, mode)) {    // false: Steuerport nicht erreichbar
                ip = candidate;
                name = d.name;
                return true;
            }
        }
    }
    return false;
}

} // namespace parlio
