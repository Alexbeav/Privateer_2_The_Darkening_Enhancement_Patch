// Standalone exercise of the public v1 script API. No game files required.
#include "P2Script.h"
#include <cstdio>
#include <fstream>
#include <iterator>
#include <limits>
using namespace P2Script;
using std::string;
static int fails;
static void check(bool passed, const char* text) {
    std::printf("%s %s\n", passed ? "PASS" : "FAIL", text);
    if (!passed) ++fails;
}
static string read(const char* path) {
    std::ifstream in(path);
    return string(std::istreambuf_iterator<char>(in), {});
}
int main(int argc, char** argv) {
    if (argc != 3) return 2;
    string error;
    Program move, gauges;
    Inputs in;
    Outputs out;
    in.top = 16; in.limit = 20; in.strength = .5f; in.hz = 30;
    in.ramp = .4f; in.demand = 32; in.boost = 1; in.x = 1;
    in.shield = .75f; in.fuel = .25f; in.ship = 25;
    auto script = read(argv[1]);
    check(move.compile(script, Event::Flight, error), "pack flight script compiles");
    auto run = [&] {
        in.last_x = in.last_y = 0;
        for (int i = 0; i < 16; ++i) {
            if (!move.run(in, out)) return false;
            in.last_x = out.x; in.last_y = out.y;
        }
        return true;
    };
    check(run() && out.x == 8 && !out.y && !out.redirect, "stock script reaches half speed");
    in.burning = 1;
    check(run() && out.x == 16 && !out.y && out.redirect, "boost changes speed and requests redirection");
    in.burning = 0;
    auto at = script.find("strength * top");
    if (at == string::npos) return 3;
    script.replace(at, 14, "0.25 * top");
    check(move.compile(script, Event::Flight, error) && run() && out.x == 4, "editing only the program changes speed to one quarter");
    auto cockpit = read(argv[2]);
    check(gauges.compile(cockpit, Event::Cockpit, error) && gauges.run(in, out) && out.x == .75f && out.y == .25f, "shield and fuel feed independent instruments");
    in.shield = .12f;in.fuel = .6f;
    check(gauges.run(in, out) && out.x == .12f && out.y == .6f, "instruments respond to changed inputs");
    check(!move.compile(cockpit, Event::Flight, error), "cockpit cannot control a ship");
    check(!gauges.compile("cockpit 1\nleft=last_x\nright=1", Event::Cockpit, error), "cockpit has no flight control inputs");
    const string header = "flight 1\n", suffix = "\nout_y=0\nredirect=0\n";
    for (auto expression : {"x=1", "unknown", "a[a]", "read(1,2)", "exec(1,2)", "1;run", "1.0.2", "1 +", "(1", "1000001",
        "choose(1,2)", "1\nx=1", "1\nout_x=2", "1\nwhile=while+1", "1\n#\x7f"}) {
        check(!move.compile(header + "out_x=" + expression + suffix, Event::Flight, error)
            && !move.run(in, out) && !out.x && !out.y && !out.redirect, "bad expression rejected without stale output");
    }
    check(!move.compile("flight 2\nout_x=1" + suffix, Event::Flight, error), "unknown API version rejected");
    check(!move.compile(header + "out_x=1\nout_y=0", Event::Flight, error), "missing output rejected");
    check(!move.compile(header + "out_x=" + string(40,'-') + "1" + suffix, Event::Flight, error), "nesting bounded");
    string long_expr = "0";
    for (int i = 0; i < 400; ++i) long_expr += "+1";
    check(!move.compile(header + "out_x=" + long_expr + suffix, Event::Flight, error), "instruction count bounded");
    check(!move.compile(header + "out_x=1" + suffix + "#" + string(8192,'x'), Event::Flight, error), "source size bounded");
    check(!move.compile(header + "out_x=1" + suffix + string(1,'\0'), Event::Flight, error), "embedded zero rejected");
    for (auto expression : {"x / 0", "sqrt(-1)", "1000000 * 1000000"})
        check(move.compile(header + "out_x=" + expression + suffix, Event::Flight, error) && !move.run(in,out) && !out.x, "arithmetic fault clears output");
    in.x = std::numeric_limits<float>::quiet_NaN();
    check(move.compile(header+"out_x=x"+suffix, Event::Flight,error) && !move.run(in,out), "non-finite host input rejected");
    return fails ? 1 : 0;
}