#pragma once
// Privateer 2 mod API 1. Compile expressions when a pack loads. Each instruction
// reads only inputs or earlier results. No jumps, callbacks, heap or game pointers
// in the evaluator. Flight and cockpit programs have separate capabilities.
#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>

namespace P2Script {

enum { MaxBytes = 8192, MaxCode = 384, MaxNames = 64, MaxDepth = 16 };
enum class Event { Flight, Cockpit };

struct Inputs {
    float x = 0, y = 0, last_x = 0, last_y = 0, hz = 0, top = 0, limit = 0, demand = 0, throttle = 0;
    float burning = 0, strength = 0, ramp = 0, boost = 0, ship = 0;
    float fuel = 0, heat = 0, jump = 0, shield = 0, armour = 0, locked = 0;
};
struct Outputs { float x = 0, y = 0, redirect = 0; };

class Program {
    enum class Op { Value, Input, Neg, Add, Sub, Mul, Div, Min, Max, Abs, Sqrt, Greater, Choose };
    struct Step {
        Op op;
        int a, b, c;
        float value;
        float Inputs::* field;
    };
    std::vector<Step> code;
    int x = -1, y = -1, redirect = -1;

    class Compiler {
        Program& program;
        std::map<std::string, int> names;
        std::string line;
        size_t at = 0;
        struct Invalid { const char* message; };
        void skip() { while (at < line.size() && (line[at] == ' ' || line[at] == '\t')) ++at; }
        bool take(char c) {
            skip();
            if (at == line.size() || line[at] != c) return false;
            ++at;
            return true;
        }
        void need(char c) { if (!take(c)) throw Invalid{ "expected punctuation" }; }
        bool digit() const { return at < line.size() && line[at] >= '0' && line[at] <= '9'; }
        bool letter() const { return at < line.size() && ((line[at] >= 'a' && line[at] <= 'z') || line[at] == '_'); }
        std::string name() {
            skip();
            const size_t start = at;
            if (!letter()) throw Invalid{ "expected a name" };
            while (letter() || digit()) ++at;
            if (at - start > 32) throw Invalid{ "name too long" };
            return line.substr(start, at - start);
        }
        int emit(Op op, int a = 0, int b = 0, int c = 0, float value = 0, float Inputs::* field = nullptr) {
            if (program.code.size() >= MaxCode) throw Invalid{ "too many operations" };
            program.code.push_back({ op, a, b, c, value, field });
            return (int)program.code.size() - 1;
        }
        void input(const char* key, float Inputs::* field) { names[key] = emit(Op::Input, 0, 0, 0, 0, field); }
        int number() {
            double n = 0;
            while (digit()) {
                n = n * 10 + (line[at++] - '0');
                if (n > 1000000) throw Invalid{ "number too large" };
            }
            if (at < line.size() && line[at] == '.') {
                ++at;
                if (!digit()) throw Invalid{ "incomplete decimal" };
                double weight = 1;
                while (digit()) n += (line[at++] - '0') * (weight *= .1);
            }
            if (n > 1000000) throw Invalid{ "number too large" };
            return emit(Op::Value, 0, 0, 0, (float)n);
        }
        int atom(int depth) {
            if (depth > MaxDepth) throw Invalid{ "expression nested too deeply" };
            if (take('-')) return emit(Op::Neg, atom(depth + 1));
            if (take('(')) {
                int id = expression(depth + 1);
                need(')');
                return id;
            }
            if (digit()) return number();
            const auto key = name();
            if (!take('(')) {
                auto i = names.find(key);
                if (i == names.end()) throw Invalid{ "unknown input or local" };
                return i->second;
            }
            const int a = expression(depth + 1);
            if (key == "abs" || key == "sqrt") {
                need(')');
                return emit(key == "abs" ? Op::Abs : Op::Sqrt, a);
            }
            need(',');
            const int b = expression(depth + 1);
            if (key == "choose") {
                need(',');
                const int c = expression(depth + 1);
                need(')');
                return emit(Op::Choose, a, b, c);
            }
            need(')');
            if (key == "min") return emit(Op::Min, a, b);
            if (key == "max") return emit(Op::Max, a, b);
            throw Invalid{ "unknown function" };
        }
        int product(int depth) {
            int id = atom(depth);
            for (;;) {
                if (take('*')) id = emit(Op::Mul, id, atom(depth));
                else if (take('/')) id = emit(Op::Div, id, atom(depth));
                else return id;
            }
        }
        int sum(int depth) {
            int id = product(depth);
            for (;;) {
                if (take('+')) id = emit(Op::Add, id, product(depth));
                else if (take('-')) id = emit(Op::Sub, id, product(depth));
                else return id;
            }
        }
        int expression(int depth) {
            const int a = sum(depth);
            return take('>') ? emit(Op::Greater, a, sum(depth)) : a;
        }
    public:
        explicit Compiler(Program& p) : program(p) {}
        bool compile(const std::string& source, Event event, std::string& error) {
            int row = 0;
            try {
                if (source.empty() || source.size() > MaxBytes) throw Invalid{ "bad source size" };
                for (unsigned char c : source)
                    if ((c < 32 && c != '\n' && c != '\r' && c != '\t') || c > 126) throw Invalid{ "expected plain ASCII" };
                const bool flight = event == Event::Flight;
                input("ship", &Inputs::ship);
                if (flight) {
                    input("x", &Inputs::x); input("y", &Inputs::y);
                    input("last_x", &Inputs::last_x); input("last_y", &Inputs::last_y);
                    input("hz", &Inputs::hz); input("top", &Inputs::top); input("limit", &Inputs::limit);
                    input("demand", &Inputs::demand); input("throttle", &Inputs::throttle);
                    input("burning", &Inputs::burning); input("strength", &Inputs::strength);
                    input("ramp", &Inputs::ramp); input("boost", &Inputs::boost);
                } else {
                    input("fuel", &Inputs::fuel); input("heat", &Inputs::heat); input("jump", &Inputs::jump);
                    input("shield", &Inputs::shield); input("armour", &Inputs::armour); input("locked", &Inputs::locked);
                }
                for (size_t pos = 0; pos < source.size();) {
                    ++row;
                    auto end = source.find('\n', pos);
                    if (end == std::string::npos) end = source.size();
                    line = source.substr(pos, end - pos);
                    pos = end + 1;
                    if (!line.empty() && line.back() == '\r') line.pop_back();
                    if (row == 1) {
                        if (line != (flight ? "flight 1" : "cockpit 1")) throw Invalid{ "wrong event or API version" };
                        continue;
                    }
                    line = line.substr(0, line.find('#'));
                    at = 0;
                    skip();
                    if (at == line.size()) continue;
                    const auto key = name();
                    if (names.size() >= MaxNames || names.count(key)) throw Invalid{ "too many names or duplicate assignment" };
                    need('=');
                    const int value = expression(0);
                    skip();
                    if (at != line.size()) throw Invalid{ "unexpected text" };
                    names[key] = value;
                }
                auto result = [&](const char* key) {
                    auto i = names.find(key);
                    if (i == names.end()) throw Invalid{ "missing required output" };
                    return i->second;
                };
                program.x = result(flight ? "out_x" : "left");
                program.y = result(flight ? "out_y" : "right");
                if (flight) program.redirect = result("redirect");
                return true;
            } catch (Invalid failure) {
                error = "line " + std::to_string(row) + ", " + failure.message;
                return false;
            }
        }
    };
public:
    bool compile(const std::string& source, Event event, std::string& error) {
        *this = Program();
        error.clear();
        if (Compiler(*this).compile(source, event, error)) return true;
        *this = Program();
        return false;
    }
    bool run(const Inputs& inputs, Outputs& outputs) const noexcept {
        outputs = {};
        if (x < 0 || y < 0) return false;
        float slots[MaxCode]{};
        int index = 0;
        for (const Step& s : code) {
            const float a = slots[s.a], b = slots[s.b];
            float value = 0;
            switch (s.op) {
            case Op::Value: value = s.value; break;
            case Op::Input: value = inputs.*s.field; break;
            case Op::Neg: value = -a; break;
            case Op::Add: value = a + b; break;
            case Op::Sub: value = a - b; break;
            case Op::Mul: value = a * b; break;
            case Op::Div: if (!b) return false; value = a / b; break;
            case Op::Abs: value = std::fabs(a); break;
            case Op::Sqrt: if (a < 0) return false; value = std::sqrt(a); break;
            case Op::Min: value = (std::min)(a, b); break;
            case Op::Max: value = (std::max)(a, b); break;
            case Op::Greater: value = a > b ? 1.f : 0.f; break;
            case Op::Choose: value = a != 0 ? b : slots[s.c]; break;
            }
            if (!(value >= -1.0e8f && value <= 1.0e8f)) return false;
            slots[index++] = value;
        }
        outputs = { slots[x], slots[y], redirect < 0 ? 0.f : slots[redirect] };
        return true;
    }
};
} // namespace P2Script
