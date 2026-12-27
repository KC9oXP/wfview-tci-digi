// Worked-before and decode highlighting as WSJT-X does it: AD1C cty.dat lookups
// (engine/ctydat.h), ADIF reading, new DXCC / grid / call / zone status, the colour
// priority list, and importing WSJT-X's own colours from WSJT-X.ini (engine/workedb4.h).
// Run from the source tree root, or pass it: test_workedb4 <source dir>
#include "gridstate.h"
#include "workedb4.h"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

static int g_fail = 0;
#define CHECK(cond)                                                                                                    \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            std::printf("  FAIL line %d: %s\n", __LINE__, #cond);                                                      \
            ++g_fail;                                                                                                  \
        }                                                                                                              \
        else                                                                                                           \
            std::printf("  ok   %s\n", #cond);                                                                         \
    } while (0)

static std::string readFile(const std::string &path)
{
    std::ifstream f(path, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

static bool has(const std::vector<wb::Highlight> &v, wb::Highlight h)
{
    return std::find(v.begin(), v.end(), h) != v.end();
}

int main(int argc, char **argv)
{
    const std::string root = argc > 1 ? std::string(argv[1]) + "/" : std::string();
    cty::Database db;

    std::printf("cty.dat\n");
    const size_t n = db.load(readFile(root + "resources/cty.dat"));
    std::printf("    %zu entities, version %s\n", n, db.version().c_str());
    CHECK(n > 340);
    CHECK(db.version().rfind("VER", 0) == 0);
    cty::Record r = db.lookup("KC9OXP");
    CHECK(r.found && r.name == "United States" && r.continent == "NA" && r.cqZone == 4);
    r = db.lookup("W1AW");
    CHECK(r.found && r.cqZone == 5 && r.ituZone == 8);
    r = db.lookup("JA1ABC");
    CHECK(r.found && r.name == "Japan" && r.continent == "AS");
    r = db.lookup("VK3GG");
    CHECK(r.found && r.name == "Australia" && r.continent == "OC" && r.cqZone == 30);
    r = db.lookup("G4ABC");
    CHECK(r.found && r.name == "England");
    r = db.lookup("PJ4/K1ABC");
    CHECK(r.found && r.name == "Bonaire");
    r = db.lookup("K1ABC/P");
    CHECK(r.found && r.name == "United States");
    r = db.lookup("K1ABC/4");
    CHECK(r.found && r.name == "United States");
    r = db.lookup("KH6XX");
    CHECK(r.found && r.name == "Hawaii");
    r = db.lookup("K1ABC/MM");
    CHECK(!r.found);
    r = db.lookup("KG4ABC"); // not a 2x1 / 2x3: mainland US
    CHECK(r.found && r.name == "United States");
    r = db.lookup("KG4AB"); // 2x2... WSJT-X: size 5 counts as Guantanamo
    CHECK(r.found && r.name == "Guantanamo Bay");
    // District and state after the "/" (W1AW/5LA is not in Liberia, W1AW/8MI not in Japan).
    r = db.lookup("W1AW/8MI");
    std::printf("  W1AW/8MI: %s, CQ zone %d, ITU zone %d\n", r.name.c_str(), r.cqZone, r.ituZone);
    CHECK(r.name == "United States" && r.cqZone == 4 && r.state == "MI" && r.continent == "NA");
    r = db.lookup("W1AW/5LA");
    CHECK(r.name == "United States" && r.cqZone == 4 && r.state == "LA");
    r = db.lookup("W1AW/PA");
    CHECK(r.name == "United States" && r.cqZone == 5 && r.state == "PA");
    CHECK(db.lookup("W1AW/7AK").name == "Alaska" && db.lookup("W1AW/6HI").name == "Hawaii");
    CHECK(db.lookup("W1AW/250").name == "United States" && db.lookup("DL1ABC/70").name == "Fed. Rep. of Germany");
    const char *suffixes[] = {"1CT", "1MA", "1ME", "1NH", "1RI", "1VT", "2NJ", "2NY", "3DE", "3MD", "3PA", "4AL",
                              "4FL", "4GA", "4KY", "4NC", "4SC", "4TN", "4VA", "5AR", "5LA", "5MS", "5NM", "5OK",
                              "5TX", "6CA", "7AZ", "7ID", "7MT", "7NV", "7OR", "7UT", "7WA", "7WY", "8MI", "8OH",
                              "8WV", "9IL", "9IN", "9WI", "0CO", "0IA", "0KS", "0MN", "0MO", "0ND", "0NE", "0SD"};
    int inUs = 0;
    for (const char *s : suffixes)
        inUs += db.lookup(std::string("W1AW/") + s).name == "United States";
    CHECK(inUs == 48);
    // Real prefixes after the "/" still count, and others' calls are not touched.
    CHECK(db.lookup("K1ABC/3DA").name != "United States" && db.lookup("K1ABC/PA").name == "Netherlands");
    CHECK(db.lookup("K1ABC/8J1").name == "Japan" && db.lookup("W1AW/KH6").name == "Hawaii");
    CHECK(db.lookup("DL1ABC/5LA").name == "Liberia" && db.lookup("W1AW/PR").name == "Puerto Rico");
    CHECK(cty::effectivePrefix("PJ4/K1ABC") == "PJ4" && cty::effectivePrefix("K1ABC/QRP") == "K1ABC");
    CHECK(cty::Database::shortName("United States") == "U.S.A.");
    CHECK(cty::Database::shortName("Fed. Rep. of Germany") == "Germany");
    CHECK(cty::Database::shortName("Cayman Islands") == "Cayman Is.");

    std::printf("ADIF\n");
    const std::string adif = "ADIF Export\n<adif_ver:5>3.1.1\n<programid:6>WSJT-X\n<eoh>\n"
                             "<call:4>W1AW <gridsquare:4>FN31 <mode:3>FT8 <band:3>20m <eor>\n"
                             "<call:6>JA1ABC <gridsquare:6>PM95uq <mode:4>MFSK <submode:3>FT4 <freq:9>14.080000 <eor>\n"
                             "<CALL:5>G4ABC <MODE:3>FT8 <BAND:3>40M <EOR>\n";
    std::vector<wb::AdifQso> qs;
    wb::readAdif(adif, [&](const wb::AdifQso &q) { qs.push_back(q); });
    CHECK(qs.size() == 3);
    CHECK(qs[0].call == "W1AW" && qs[0].grid == "FN31" && qs[0].band == "20m" && qs[0].mode == "FT8");
    CHECK(qs[1].mode == "FT4" && qs[1].band == "20m" && qs[1].grid == "PM95");
    CHECK(qs[2].band == "40m");

    std::printf("Worked before\n");
    wb::Book book;
    for (const auto &q : qs)
        book.add(q, db);
    CHECK(book.qsos() == 3);
    wb::Status s = book.status("W1AW", "FN31", "20m", "", db);
    CHECK(s.call && s.callBand && s.grid && s.dxcc && s.dxccBand && s.cont && s.cq);
    s = book.status("W1AW", "FN31", "40m", "", db);
    CHECK(s.call && !s.callBand && !s.gridBand && !s.dxccBand && s.dxcc);
    s = book.status("K7XYZ", "DN31", "20m", "", db);
    CHECK(!s.call && !s.grid && s.dxcc && s.dxccBand && !s.cq); // CQ zone 3 is new
    s = book.status("VK3GG", "", "20m", "", db);
    CHECK(!s.dxcc && !s.cont && s.grid && s.gridBand); // no grid sent: not a new grid
    s = book.status("JA1ABC", "PM95", "20m", "FT8", db); // worked on FT4: new for FT8 by mode
    CHECK(!s.call && !s.dxcc);
    s = book.status("JA1ABC", "PM95", "20m", "FT4", db);
    CHECK(s.call && s.dxcc);

    std::printf("Highlighting\n");
    const std::vector<wb::Style> def = wb::defaults();
    std::vector<wb::Highlight> t = wb::cqTypes(book.status("VK3GG", "QF22", "20m", "", db), false);
    CHECK(has(t, wb::DXCC) && has(t, wb::Continent) && has(t, wb::CQ) && !has(t, wb::LotW));
    wb::Colours c = wb::pick(def, t);
    CHECK(c.top == wb::Continent && c.bg == 0xff0063); // new continent outranks new DXCC
    CHECK(wb::appendage(c.top, db.lookup("VK3GG")) == "OC");
    t = wb::cqTypes(book.status("W1AW", "FN31", "20m", "", db), true);
    c = wb::pick(def, t);
    CHECK(c.top == wb::CQ && c.bg == 0x66ff66); // LotW is off by default
    CHECK(wb::appendage(c.top, db.lookup("W1AW")) == "U.S.A.");
    std::vector<wb::Style> mine = def;
    for (auto &x : mine)
        if (x.type == wb::LotW)
            x.enabled = true;
    c = wb::pick(mine, t);
    CHECK(c.fg == 0x990000 && c.bg == 0x66ff66); // LoTW gives the text colour, CQ the background
    t = wb::cqTypes(book.status("W1AW", "FN31", "40m", "", db), false);
    c = wb::pick(def, t);
    CHECK(c.top == wb::ContinentBand && c.bg == 0xff99c2); // only EU worked on 40 m so far
    for (auto &x : mine)
        if (x.type == wb::ContinentBand || x.type == wb::CQZoneBand)
            x.enabled = false;
    c = wb::pick(mine, t);
    CHECK(c.top == wb::DXCCBand && c.bg == 0xffaaff); // new DXCC on band (grid/call-on-band off)
    // A reordered, recoloured list survives a save/load round trip.
    std::vector<wb::Style> custom = def;
    std::swap(custom[0], custom[7]);
    custom[0].bg = 0x123456;
    custom[3].enabled = false;
    const std::vector<wb::Style> back = wb::load(wb::save(custom));
    CHECK(back.size() == custom.size() && back[0].type == wb::DXCC && back[0].bg == 0x123456 && !back[3].enabled);
    CHECK(wb::load("garbage").size() == size_t(wb::Count));
    CHECK(wb::load("CQ,1,,#00ff00")[wb::Count - 2].type == wb::CQ || wb::load("CQ,1,,#00ff00")[0].type == wb::CQ);

    std::printf("WSJT-X.ini import\n");
    const wb::WsjtxIni ini = wb::readWsjtxIni(readFile(root + "tests/data-wsjtx.ini"));
    CHECK(ini.byMode && ini.myCall == "KC9OXP");
    CHECK(ini.colours.size() == size_t(wb::Count));
    auto find = [&](wb::Highlight h) -> wb::Style
    {
        for (const auto &x : ini.colours)
            if (x.type == h)
                return x;
        return wb::Style {wb::Count};
    };
    auto index = [&](wb::Highlight h) -> int
    {
        for (size_t i = 0; i < ini.colours.size(); ++i)
            if (ini.colours[i].type == h)
                return int(i);
        return -1;
    };
    CHECK(find(wb::CQ).bg == 0x66ff66 && find(wb::CQ).fg == wb::kNone && find(wb::CQ).enabled);
    CHECK(find(wb::MyCall).bg == 0xff6666);
    CHECK(find(wb::Tx).bg == 0xffff00);
    CHECK(!find(wb::DXCC).enabled && find(wb::DXCC).fg == 0x123456 && find(wb::DXCC).bg == 0xff00ff);
    CHECK(find(wb::LotW).fg == 0x990000 && find(wb::LotW).bg == wb::kNone);
    // The file's order is kept (CQ first there), types it lacks slot in after their default neighbour.
    CHECK(index(wb::CQ) == 0 && index(wb::CQ) < index(wb::MyCall) && index(wb::MyCall) < index(wb::Tx)
          && index(wb::Tx) < index(wb::DXCC) && index(wb::DXCC) < index(wb::LotW));
    CHECK(index(wb::DXCCBand) == index(wb::DXCC) + 1);
    CHECK(wb::iniUnescape("\\x3\\x43Q\\0")
          == std::string("\x03"
                         "CQ",
                         3)
              + std::string(1, '\0'));

    std::printf("State / province from the grid\n");
    gs::Table states;
    CHECK(states.load(readFile(root + "resources/gridstate.txt")) > 2000);
    CHECK(states.lookup("EN71", "US") == "IN" && states.lookup("EN71ar", "US") == "IN");
    CHECK(states.lookup("FN31", "US") == "CT");
    CHECK(states.lookup("FN03", "CA") == "ON" && states.lookup("FN03", "US") == "NY"); // border grid
    CHECK(states.lookup("QF22", "AU") == "VIC");
    CHECK(states.lookup("BP51", "US") == "AK");
    CHECK(states.lookup("JO01", "US").empty() && states.lookup("EN71", "").empty());
    CHECK(gs::isoFor(db.lookup("VK3GG").name) == "AU" && gs::isoFor(db.lookup("KL7AA").name) == "US");
    CHECK(gs::isoFor(db.lookup("G4ABC").name).empty());

    std::printf("LoTW users\n");
    wb::LotwUsers lotw;
    const long today = wb::LotwUsers::daysFromCivil(2026, 12, 20);
    lotw.load("W1AW,2026-12-01,10:00:00\nOLDCALL,2020-01-01,00:00:00\n", today, 365);
    CHECK(lotw.user("w1aw") && !lotw.user("OLDCALL") && lotw.size() == 1);

    std::printf(g_fail ? "\n%d FAILED\n" : "\nALL PASSED\n", g_fail);
    return g_fail ? 1 : 0;
}
