// Kommandozeilen-Testtreiber fuer ParlioControl:
//   parlio_ctl_test <ip> <port> <iq|rf> <auto|soft|fpga>
// Ausgabe: "ok soft=<0|1> before=<none|raw|duc>"  oder  "error: <Meldung>"
#include "../ParlioControl.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

int main(int argc, char** argv) {
    if (argc != 5) { std::fprintf(stderr, "usage: %s ip port iq|rf auto|soft|fpga\n", argv[0]); return 2; }
    parlio::DucChoice c = parlio::DucChoice::Auto;
    if (!std::strcmp(argv[4], "soft")) c = parlio::DucChoice::Soft;
    if (!std::strcmp(argv[4], "fpga")) c = parlio::DucChoice::Fpga;
    parlio::Plan p = parlio::prepare(argv[1], std::atoi(argv[2]), !std::strcmp(argv[3], "iq"), c);
    if (!p.ok) { std::printf("error: %s\n", p.error.c_str()); return 1; }
    const char* before = p.before == parlio::Mode::Duc ? "duc" : p.before == parlio::Mode::Raw ? "raw" : "none";
    std::printf("ok soft=%d before=%s\n", p.softDuc ? 1 : 0, before);
    return 0;
}
