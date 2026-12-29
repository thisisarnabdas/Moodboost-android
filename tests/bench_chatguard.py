#!/usr/bin/env python3
"""ChatGuard moderate() identical-output check + latency benchmark (VM/host).

Stdlib only; compiles a tiny harness against <tree>/moderation/core (Qt6Core
only, Stage2/ONNX off) when a host Qt6 + C++23 compiler are available.
Desktop moderation/CMakeLists.txt requires Qt 6.12.0 EXACT for the full
build, but the core itself only needs QtCore -- this script therefore tries
pkg-config Qt6Core / $QT_DIR / qmake6 directly and does NOT relax the app
build gate. If no host Qt6 exists it prints SKIP and exits 2 (not a pass):
coordinator re-runs post-merge on the build host / cheap Android device.
Numbers from a VM are labelled VM-only and are NOT device latency.

Corpus: moderation/tests/{stage1_golden,adversarial_cases,contact_info_cases}
.json when present in the tree, plus built-in Bangla/Banglish/English samples.
Checks: (1) moderate() twice per input -> bit-identical action/score/reason;
(2) golden action matches (score within the file's tolerance is reported,
    not asserted across compilers); (3) adversarial/contact expectations.
Reports load time, per-call p50/p95/max, throughput. No user content: the
corpus is synthetic/test data only.

Usage: bench_chatguard.py --tree patched/ [--rounds 20] [--cxx clang++]
Exit 0 pass, 1 mismatch/compile error, 2 SKIP (no host Qt6/compiler/asset).
"""
import argparse
import json
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

HARNESS = r"""
#include "core/ModerationEngine.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QTextStream>
#include <algorithm>
#include <cstdio>
#include <vector>
using namespace moodboost::chatguard;
int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    if (argc < 4) { std::fprintf(stderr, "usage: bench ASSET CORPUS ROUNDS\n"); return 2; }
    QElapsedTimer loadT; loadT.start();
    auto engine = ModerationEngine::loadFromFile(QString::fromUtf8(argv[1]));
    if (!engine) { std::fprintf(stderr, "load failed: %s\n", loadErrorName(engine.error())); return 1; }
    const double loadMs = loadT.nsecsElapsed() / 1e6;
    QFile f(QString::fromUtf8(argv[2]));
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return 2;
    QStringList lines = QTextStream(&f).readAll().split('\n');
    // corpus lines: expectedAction<TAB>text   (expected: Allow|Nudge|Block|any|nudge_or_block|contact_*)
    struct Case { QString expect; QString text; };
    std::vector<Case> cases;
    for (const QString& line : lines) {
        int tab = line.indexOf('\t');
        if (tab < 0) continue;
        cases.push_back({line.left(tab), line.mid(tab + 1)});
    }
    const int rounds = QString::fromUtf8(argv[3]).toInt();
    auto name = [](Action a){ return a==Action::Block?"Block":a==Action::Nudge?"Nudge":"Allow"; };
    int mismatches = 0, expectationFailures = 0;
    std::vector<double> perCallUs;
    QElapsedTimer total; total.start();
    for (int r = 0; r < rounds; ++r) {
        for (const Case& c : cases) {
            QElapsedTimer t; t.start();
            ModerationResult a = engine->moderate(c.text);
            perCallUs.push_back(t.nsecsElapsed() / 1e3);
            ModerationResult b = engine->moderate(c.text);
            if (a.action != b.action || a.score != b.score || a.reason != b.reason
                || a.stageUsed != b.stageUsed) {
                if (++mismatches <= 5)
                    std::fprintf(stderr, "NONDETERMINISTIC: %s\n", qPrintable(c.text.left(60)));
            }
            if (r == 0) {
                const QString got = name(a.action);
                bool ok = c.expect == "any" || c.expect == got
                    || (c.expect == "nudge_or_block" && got != "Allow")
                    || (c.expect == "allow_or_nudge" && got != "Block")
                    || (c.expect == "None" && !a.reason.startsWith("contact_"))
                    || (c.expect.startsWith("contact_") && a.reason == c.expect);
                if (!ok) {
                    ++expectationFailures;
                    std::fprintf(stderr, "EXPECT %s got %s/%s score=%.4f: %s\n",
                                 qPrintable(c.expect), qPrintable(got),
                                 qPrintable(a.reason), double(a.score),
                                 qPrintable(c.text.left(60)));
                }
            }
        }
    }
    const double totalMs = total.nsecsElapsed() / 1e6;
    std::sort(perCallUs.begin(), perCallUs.end());
    auto pct = [&](double q){ return perCallUs.empty() ? 0.0 :
        perCallUs[std::min(perCallUs.size()-1, size_t(q * perCallUs.size()))]; };
    std::printf("cases=%zu rounds=%d calls=%zu load_ms=%.2f total_ms=%.2f "
                "p50_us=%.1f p95_us=%.1f max_us=%.1f calls_per_sec=%.0f "
                "nondeterministic=%d expectation_failures=%d\n",
                cases.size(), rounds, perCallUs.size() * 2, loadMs, totalMs,
                pct(0.50), pct(0.95), perCallUs.empty() ? 0.0 : perCallUs.back(),
                totalMs > 0 ? (perCallUs.size() * 2) / (totalMs / 1e3) : 0.0,
                mismatches, expectationFailures);
    return (mismatches || expectationFailures) ? 1 : 0;
}
"""

BUILTIN = [
    ("any", "ajke mon ta ektu bhalo lagche, dhonnobad shobar jonno"),
    ("any", "আজ মনটা একটু ভালো লাগছে"),
    ("contact_phone", "amar number 01712345678, whatsapp e knock dio"),
    ("any", "I had a rough day but a walk helped a little."),
    ("any", "tumi khub bhalo bondhu, pase thakar jonno dhonnobad"),
]


def find(tree: Path, *relparts):
    for rel in relparts:
        p = tree / rel
        if p.exists():
            return p
    return None


def qt_flags():
    """(cflags, libs) for Qt6Core or None."""
    if shutil.which("pkg-config"):
        r = subprocess.run(["pkg-config", "--cflags", "--libs", "Qt6Core"],
                           capture_output=True, text=True)
        if r.returncode == 0 and r.stdout.strip():
            return r.stdout.split()
    qt_dir = os.environ.get("QT_DIR") or os.environ.get("CMAKE_PREFIX_PATH", "")
    for base in [Path(p) for p in qt_dir.split(":") if p]:
        inc, lib = base / "include", base / "lib"
        if (inc / "QtCore").is_dir():
            return [f"-I{inc}", f"-I{inc}/QtCore", f"-L{lib}", "-lQt6Core",
                    f"-Wl,-rpath,{lib}"]
    for qmake in ("qmake6", "qmake"):
        if shutil.which(qmake):
            r = subprocess.run([qmake, "-query", "QT_INSTALL_HEADERS"],
                               capture_output=True, text=True)
            libs = subprocess.run([qmake, "-query", "QT_INSTALL_LIBS"],
                                  capture_output=True, text=True)
            if r.returncode == 0:
                inc, lib = r.stdout.strip(), libs.stdout.strip()
                return [f"-I{inc}", f"-I{inc}/QtCore", f"-L{lib}", "-lQt6Core",
                        f"-Wl,-rpath,{lib}"]
    return None


def load_corpus(tree: Path):
    cases = list(BUILTIN)
    tests = find(tree, "moderation/tests")
    if tests:
        golden = tests / "stage1_golden.json"
        if golden.is_file():
            for c in json.loads(golden.read_text())["cases"]:
                cases.append((c["action"], c["text"]))
        adv = tests / "adversarial_cases.json"
        if adv.is_file():
            for c in json.loads(adv.read_text())["cases"]:
                exp = {"block": "Block", "allow": "allow_or_nudge"}.get(
                    c["expect"], c["expect"])
                cases.append((exp, c["text"]))
        contact = tests / "contact_info_cases.json"
        if contact.is_file():
            for c in json.loads(contact.read_text())["cases"]:
                cases.append((c["expect"], c["text"]))
    # one line per case; embedded newlines/tabs would corrupt the format
    return [(e, " ".join(t.split())) for e, t in cases if t.strip()]


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--tree", required=True, type=Path)
    ap.add_argument("--rounds", type=int, default=20)
    ap.add_argument("--cxx", default=os.environ.get("CXX", ""))
    args = ap.parse_args()
    tree = args.tree

    core = find(tree, "moderation/core")
    asset = find(tree, "moderation/assets/chatguard_stage1.bin",
                 "assets/chatguard_stage1.bin", "data/chatguard_stage1.bin")
    if not core or not asset:
        print(f"SKIP: no moderation/core or chatguard_stage1.bin under {tree} "
              "(expected on pristine Android; slice B adds both)")
        return 2
    cxx = args.cxx or shutil.which("clang++") or shutil.which("g++")
    flags = qt_flags()
    if not cxx or not flags:
        print(f"SKIP: host toolchain incomplete (cxx={cxx!r}, Qt6Core flags="
              f"{'found' if flags else 'NOT FOUND'}). Re-run on the Qt 6.12 "
              "build host; VM numbers would be VM-only anyway.")
        return 2

    sources = [core / n for n in ("Normalizer.cpp", "FastRules.cpp",
               "ContactInfoGuard.cpp", "Stage1LinearModel.cpp",
               "ModerationEngine.cpp")]
    missing = [str(s) for s in sources if not s.is_file()]
    if missing:
        print(f"SKIP: moderation core incomplete, missing {missing}")
        return 2

    with tempfile.TemporaryDirectory(prefix="chatguard-bench-") as td:
        td = Path(td)
        (td / "bench.cpp").write_text(HARNESS)
        corpus = load_corpus(tree)
        (td / "corpus.tsv").write_text(
            "\n".join(f"{e}\t{t}" for e, t in corpus), encoding="utf-8")
        exe = td / "bench"
        cmd = [cxx, "-std=c++23", "-O2", "-fPIC",
               "-DCHATGUARD_ENABLE_STAGE2=0",
               f"-I{tree / 'moderation'}", str(td / "bench.cpp"),
               *[str(s) for s in sources], *flags, "-o", str(exe)]
        print("+", " ".join(cmd))
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode != 0:
            print(r.stdout[-4000:], r.stderr[-4000:], file=sys.stderr)
            print("FAIL: harness compile error (see above)")
            return 1
        print(f"corpus={len(corpus)} cases (golden+adversarial+contact+builtin), "
              f"asset={asset} ({asset.stat().st_size} B) [VM/host only]")
        r = subprocess.run([str(exe), str(asset), str(td / "corpus.tsv"),
                            str(args.rounds)], capture_output=True, text=True)
        sys.stdout.write(r.stdout)
        sys.stderr.write(r.stderr)
        return r.returncode


if __name__ == "__main__":
    sys.exit(main())
