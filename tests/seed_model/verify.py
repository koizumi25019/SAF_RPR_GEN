"""Concrete LFSR and bit-parallel SAF oracle for the supplied gate-level circuits."""
import argparse
import csv
import math
import operator
import os
import re
import subprocess
import tempfile
from collections import defaultdict
from functools import reduce
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
MODELS = ROOT / "input/seed_models"
CIRCUITS = ROOT / "input/circuit/saf"
FAULTS = {"c17a": 22, "s27_C": 32, "s208_C": 215, "s298_C": 308, "s5378_C": 51}


def declarations(source, kind):
    return re.search(r"\b" + kind + r"\s+([^;]+);", source)[1].replace(",", " ").split()


class Circuit:
    def __init__(self, path):
        source = path.read_text()
        self.inputs = declarations(source, "input")
        self.outputs = declarations(source, "output")
        pattern = r"\b(INV|BUF|(?:NAND|NOR|AND|OR|EXOR|EXNOR)[2-9])\s+\w+\s*\((.*?)\);"
        pending = {}
        consumed = set()
        for kind, body in re.findall(pattern, source, re.S):
            pins = dict(re.findall(r"\.(\w+)\s*\(\s*(\w+)\s*\)", body))
            out = pins.pop("Z")
            pending[out] = (kind.rstrip("23456789"), pins)
            consumed.update(pins.values())
        self.stems = consumed.intersection(self.outputs)
        self.gates = []
        known = set(self.inputs)
        while pending:
            ready = [out for out, (_, pins) in pending.items() if known.issuperset(pins.values())]
            assert ready, pending
            for out in ready:
                self.gates.append((out, *pending.pop(out)))
                known.add(out)

    def stem(self, net):
        return net + "_stem" if net in self.stems else net

    def simulate(self, patterns, site=None, fault="sa0"):
        stuck = -int(fault[-1])
        values = {pin: stuck if self.stem(pin) == site else patterns[pin] for pin in self.inputs}
        for out, kind, pins in self.gates:
            args = [stuck if site in (f"{net}_{out}_{pin}", f"{self.stem(net)}_{out}_{pin}") else values[net]
                    for pin, net in pins.items()]
            if kind in ("BUF", "INV"):
                value = args[0]
            elif kind in ("AND", "NAND"):
                value = reduce(operator.and_, args)
            elif kind in ("OR", "NOR"):
                value = reduce(operator.or_, args)
            else:
                value = reduce(operator.xor, args)
            if kind in ("INV", "NAND", "NOR", "EXNOR"):
                value = ~value
            values[out] = stuck if self.stem(out) == site else value
        return [stuck if net == site else values[net] for net in self.outputs]


def patterns_for(seeds, feedback, taps, layout):
    patterns = defaultdict(int)
    for bit, seed in enumerate(seeds):
        state = list(map(int, seed))
        for row in layout:
            for name, tap in zip(row, taps, strict=True):
                patterns[name] |= (sum(state[i - 1] for i in tap) % 2) << bit
            state = [sum(state[i - 1] for i in feedback) % 2] + state[:-1]
    return patterns


def run(binary, work, net, config, *extra, timeout=None, error=False):
    args = [binary, "-net", net, "-seed_model", config, "-fdp", "fdp.csv",
            "-log", "log.txt", "-seed_cube", "seeds.csv", "-progress", "off", *extra]
    if timeout is not None:
        args += ["-solver_timeout", timeout]
    proc = subprocess.run(args, cwd=work, capture_output=True, text=True, timeout=60)
    assert (proc.returncode > 0 if error else proc.returncode == 0), (args, proc.stderr, proc.stdout)
    if error:
        return
    found = defaultdict(set)
    with (work / "seeds.csv").open() as stream:
        for row in csv.DictReader(stream):
            bucket = found[row["net_name"], row["f_type"]]
            assert row["seed"] not in bucket
            bucket.add(row["seed"])
    with (work / "fdp.csv").open() as stream:
        rows = list(csv.DictReader(stream))
    return rows, dict(found)


def verify(binary, work, name, large, paired=False, include=False):
    net = CIRCUITS / (name + ".v")
    circuit = Circuit(net)
    extra = []
    if large:
        config = MODELS / (name + "_lfsr100.seed")
        options = dict(line.split(maxsplit=1) for line in config.read_text().splitlines())
        taps = [[int(n) for n in line.split(":_")[1].split("_")]
                for line in (MODELS / options["taps"]).read_text().splitlines()]
        layout = [[x.strip() for x in line.split(",")]
                  for line in (MODELS / options["scan"]).read_text().splitlines()]
        feedback = [63, 100]
        extra = ["-limit", "30"]
        if name == "s5378_C":
            extra += ["-fault", Path(__file__).with_name("s5378_C_rpr_10.txt").resolve()]
    else:
        config = work / "model.seed"
        zero = "include" if include else "exclude"
        config.write_text(f"bits 4\nfeedback 3 4\nzero {zero}\ntaps taps\nscan scan\n")
        feedback = [3, 4]
        taps = [[1, 2], [2, 3], [3, 4], [1, 4]] if paired else [[1], [2], [3], [4]]
        (work / "taps").write_text("".join(f"{i}:_" + "_".join(map(str, t)) + "\n"
                                             for i, t in enumerate(taps)))
        pins = circuit.inputs + ["-"] * (-len(circuit.inputs) % 4)
        layout = [pins[i:i+4] for i in range(0, len(pins), 4)]
        (work / "scan").write_text("".join(",".join(row) + "\n" for row in layout))

    rows, found = run(binary, work, net, config, *extra, timeout="0.5" if large else None)
    if not large:
        assert (rows, found) == run(binary, work, net, config, "-jobs", "2")
    width = 100 if large else 4
    space = 2**width - int(not include)
    reps = {(r["net_name"], r["f_type"]) for r in rows if r["complete"]}
    assert len(reps) == FAULTS[name] and found.keys() <= reps
    if not large:
        domain = [f"{i:04b}" for i in range(int(not include), 16)]
        patterns = patterns_for(domain, feedback, taps, layout)
        normal = circuit.simulate(patterns)
    for row in rows:
        key = row["net_name"], row["f_type"]
        rep = row["rep_net_name"], row["rep_f_type"]
        seeds = found.get(rep, set())
        assert rep in reps and int(row["seed_count"]) == len(seeds)
        assert int(row["seed_space"]) == space
        assert math.isclose(float(row["fdp"]), len(seeds) / space, rel_tol=1e-10)
        assert row["complete"] == (str(int(not large)) if key == rep else "")
        assert row["cube_cnt"] == (str(len(seeds)) if key == rep else "")
        if large:
            if key != rep:
                continue
            assert len(seeds) == 30 and all(len(s) == width and int(s, 2) for s in seeds)
            domain = sorted(seeds)
            patterns = patterns_for(domain, feedback, taps, layout)
            normal = circuit.simulate(patterns)
        faulty = circuit.simulate(patterns, *key)
        mask = reduce(operator.or_, (a ^ b for a, b in zip(normal, faulty)))
        expected = {s for i, s in enumerate(domain) if (mask >> i) & 1}
        assert seeds == expected, (name, key, rep, seeds ^ expected)
    print(name, width, paired, include, sum(map(len, found.values())))


def boundaries(binary, work):
    net = work / "buf.v"
    net.write_text("module test(a,z);\n input a;\n output z;\n BUF G0 ( .A(a), .Z(z) );\nendmodule\n")
    config = work / "buf.seed"
    (work / "scan").write_text("a\n")
    (work / "taps").write_text("0:_1\n")
    settings = "bits 5\nfeedback 5\ntaps taps\nscan scan\n"
    config.write_text(settings)
    rows, _ = run(binary, work, net, config, "-limit", "16")
    assert {r["seed_count"] for r in rows} == {"15", "16"}
    assert all(r["complete"] == "1" for r in rows if r["cube_cnt"])
    config.write_text(settings.replace("bits 5", "bits 1").replace("feedback 5", "feedback 1"))
    rows, _ = run(binary, work, net, config, "-limit", "1")
    assert {r["seed_count"] for r in rows} == {"0", "1"}
    assert all(r["complete"] == "1" for r in rows if r["cube_cnt"])
    config.write_text(settings)
    for layout in ["a,a", "a\na", "-", "unknown", "a\n"]:  # 末尾の "a\n" は空行（空欄セル）
        (work / "scan").write_text(layout + "\n")
        run(binary, work, net, config, error=True)
    (work / "scan").write_text("a\n")
    run(binary, work, net, config, "-fdp", "scan", error=True)
    assert (work / "scan").read_text() == "a\n"
    run(binary, work, net, config, "-tdf", error=True)
    run(binary, work, net, config, timeout="nan", error=True)
    run(binary, work, net, config, timeout="-1", error=True)
    proc = subprocess.run([binary, "-net", net, "-fdp", "x.csv", "-log", "x.log", "-solver_timeout", "1"],
                          cwd=work, capture_output=True, text=True, timeout=60)
    assert proc.returncode > 0 and "-solver_timeout requires -seed_model" in proc.stderr, proc.stderr
    rows, _ = run(binary, work, net, config, timeout="1e-12")
    assert all(r["complete"] == "0" for r in rows if r["cube_cnt"])
    for bad in ["bits 5", "unknown x", "zero maybe"]:
        config.write_text(settings + bad + "\n")
        run(binary, work, net, config, error=True)
    config.write_text(settings)
    for bad in ["0:_1_1", "0:_6", "1:_1"]:
        (work / "taps").write_text(bad + "\n")
        run(binary, work, net, config, error=True)
    (work / "taps").write_text("0:_" + "_".join(map(str, range(1, 66))) + "\n")
    config.write_text(settings.replace("bits 5", "bits 65"))
    rows, found = run(binary, work, net, config, "-limit", "3")
    assert len(found) == 2
    for (_, kind), seeds in found.items():
        assert len(seeds) == 3 and all(s.count("1") % 2 != int(kind[-1]) for s in seeds)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", type=Path, required=True)
    parser.add_argument("--large", action="store_true")
    args = parser.parse_args()
    binary = args.binary.resolve()
    with tempfile.TemporaryDirectory() as folder:
        work = Path(folder)
        for name in FAULTS:
            if args.large:
                verify(binary, work, name, True)
            elif name != "s5378_C":
                for paired in (False, True):
                    for include in (False, True):
                        verify(binary, work, name, False, paired, include)
        if not args.large:
            boundaries(binary, work)
