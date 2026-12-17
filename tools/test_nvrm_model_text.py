from pathlib import Path
import subprocess
import tempfile

src = (Path(__file__).resolve().parents[1] / "kexts/NVRM/NVRM.cpp").read_text()
begin = src.index("static inline bool nvrmNameIsUnknown(")
predicate = src[begin:src.index("\n}", begin)+2]
begin = src.index("        if (nm && nm[0] && !nvrmNameIsUnknown(nm)) {")
publish = src[begin:src.index('            LOG(', begin)]
assert publish.count('setProperty("model",') == 1
code = r'''
#include <cassert>
#include <cstring>
#include <string>
struct Card {
    std::string payload;
    unsigned calls = 0;
    void setProperty(const char *key, const void *bytes, unsigned length) {
        assert(!std::strcmp(key, "model"));
        payload.assign(static_cast<const char *>(bytes), length);
        ++calls;
    }
};
''' + predicate + r'''
static void send(Card *fPCI, const char *nm) {
''' + publish + r'''
    }
}
int main() {
    for (const char *nm : {"NVIDIA GeForce RTX 3080", "NVIDIA RTX A6000", "RTX 4090 D", "X", "GPU  ", "Unknown Pro"}) {
        Card card;
        send(&card, nm);
        if (card.calls != 1 || card.payload != nm) return 1;
        for (const char *suffix : {" Core"," Memory"}) {
            const auto label = card.payload + suffix;
            assert(label == std::string(nm) + suffix && std::strlen(label.c_str()) == label.size());
        }
    }
    Card empty;
    send(&empty, nullptr);
    send(&empty, "");
    send(&empty, "Unknown");
    assert(empty.calls == 0);
}
'''
with tempfile.TemporaryDirectory() as work:
    exe = Path(work) / "model-test"
    subprocess.run(["clang++", "-std=c++17", "-Wall", "-Werror", "-O2", "-x", "c++", "-", "-o", exe],
                   input=code, text=True, check=True)
    subprocess.run([exe], check=True)
print("PASS model bytes, Core and Memory suffixes, empty and unknown guards")
