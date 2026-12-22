// Usage: engine/src/stockfish randomgames 1000 1 | tests/check_rules
// Replays engine games through the independent mailbox rules and compares every position.
#include "rules_reference.h"
string mv(M m) {
    string s{char('a' + (m.f & 7)), char('1' + (m.f >> 3)), char('a' + (m.t & 7)),
             char('1' + (m.t >> 3))};
    if (m.pr)
        s += " pnbrqk"[m.pr];
    return s;
}
int main() {
    init();
    string l;
    Pos p;
    long pos = 0, games = 0, bad = 0, drops = 0, res[4] = {}, promo = 0, ends = 0;
    int want = 0;
    auto fail = [&](string w) {
        if (bad++ < 10)
            cout << "MISMATCH " << w << " game " << games << "\n";
    };
    while (getline(cin, l)) {
        if (l[0] == 'S')
            continue;
        if (l == "G") {
            p = startpos();
            games++;
            want = 0;
            continue;
        }
        if (l[0] == 'B') {
            fail(l);
            continue;
        }
        if (l[0] == 'R') {
            int r = stoi(l.substr(2));
            res[r]++;
            if (r != want)
                fail("result " + l + " want " + to_string(want));
            continue;
        }
        if (l[0] == 'P') {
            pos++;
            if (want)
                fail("missing result");
            string b;
            const char *pc = ".PNBRQK";
            for (int i = 0; i < 64; i++)
                b += p.b[i] >= 0 ? pc[p.b[i]] : tolower(pc[-p.b[i]]);
            if (b != l.substr(2, 64))
                fail("board");
            if ((l[67] == '+') != inchk(p, p.stm))
                fail("check");
            M o[256];
            int n = legal(p, o);
            vector<string> v;
            for (int i = 0; i < n; i++)
                v.push_back(mv(o[i]));
            sort(v.begin(), v.end());
            string s;
            for (auto &x : v)
                s += " " + x;
            if (s != l.substr(68))
                fail("moves:" + s + " |" + l.substr(68));
            if (!n)
                ends++;
            continue;
        }
        if (l[0] == 'M') {
            string m = l.substr(2);
            M o[256];
            int n = legal(p, o);
            bool f = 0;
            for (int i = 0; i < n; i++)
                if (mv(o[i]) == m) {
                    Pos q;
                    make(p, o[i], q);
                    p = q;
                    f = 1;
                    break;
                }
            if (!f) {
                fail("move " + m);
                continue;
            }
            if (p.ply == 24 && !p.small) {
                M z[256];
                if (!legal(p, z)) {
                    want = inchk(p, p.stm) ? 2 : 3;
                } else {
                    for (int f = 1; f < 7; f++)
                        promo += (p.b[48 + f] == P) + (p.b[8 + f] == -P);
                    int r = collapse(p);
                    if (r)
                        want = r == 1 ? 2 : r == 2 ? 1 : 3;
                    else {
                        drops++;
                        if (inchk(p, !p.stm))
                            want = p.stm == 0 ? 1 : 2;
                    }
                }
            }
        }
    }
    printf("games %ld positions %ld drops %ld promotedAtDrop %ld results W%ld B%ld D%ld "
           "mates/stalemates %ld mismatches %ld\n",
           games, pos, drops, promo, res[1], res[2], res[3], ends, bad);
    return bad || !games;
}
