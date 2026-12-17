from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
driver = root / "kexts/NVRM"
source = (driver / "NVRM.cpp").read_text()


def method(signature):
    start = source.index(signature + "\n{")
    return source[start:source.index("\n}", start) + 2]


place = method("bool NVRM::placeLargeBar1()")
publish = method("void NVRM::publishBarFacts()")
read = method("void NVRM::readBARs()")
route = source[source.index("static bool nvrmBarRangeValid("):source.index("void NVRM::publishBarFacts()")]
assert "getPhysicalAddress(" not in route and "kIOMemoryMapperNone" in route
assert "configRead" not in route and "configWrite" not in route
assert source.count("    publishBarFacts();") == 1
assert "    fBar1Placed = bar1Placed;\n    readBARs();\n    publishBarFacts();" in source
assert "fRebar = nvrmRebarEntry(" in place[:place.index("const UInt64 fwBar1Size")]
assert "fRebar" not in place[place.index("const UInt64 fwBar1Size"):]
assert "configWrite" not in publish and "ConfigWrite" not in publish
assert "configRead" not in publish and "ConfigRead" not in publish
probe = place[place.index("    fRebar = {};"):place.index('    LOG("bar1: Resizable BAR capability')]
assert probe.count("extendedConfigRead32(") == 4
assert "ConfigWrite" not in probe and "configWrite" not in probe
selection = place[place.index("    UInt64 newSize = 0;"):place.index("            bar1Size = newSize;")]
selection += "            bar1Size = newSize;\n        }\n    }\n"
with tempfile.TemporaryDirectory() as work:
    d = Path(work)
    body = "bool NVRM::placeLargeBar1() {\n" + probe + "    observedControl = rbCtlOld;\n" + selection
    body += "    requested = bar1Size;\n    return true;\n}\n"
    (d / "bar_production.inc").write_text(body + read + "\n" + route + publish + "\n")
    for flags in (["-O2"], ["-O1", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"]):
        subprocess.run(["clang++", "-std=c++17", "-Wall", "-Wextra", "-Werror", *flags,
                        "-I", str(driver), "-I", str(d), str(root / "tools/nvrm_rebar_probe.cpp"),
                        "-o", str(d / "probe")], check=True)
        subprocess.run([str(d / "probe")], check=True, timeout=15)
