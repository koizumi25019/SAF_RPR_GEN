#!/usr/bin/env python3
"""Check -dc_method core against exhaustive simulation on random SAF circuits.

For every fault the saved cubes must (1) cover exactly the detecting vectors,
(2) detect on every completion (sound), and (3) be prime: turning any care bit
into X must admit a non-detecting completion (the UNSAT-core cube is
subset-minimal). The FDP column must also equal the XID run, serial and parallel.
"""
import argparse
import csv
from decimal import Decimal
from itertools import product
import os
from pathlib import Path
import random
import subprocess
import tempfile

from cube_output_check import read_cubes

PINS = 'ABC'


def random_circuit(seed):
    rng = random.Random(seed)
    inputs = [f'i{k}' for k in range(rng.randint(4, 8))]
    gates = []  # (name, kind, sources)
    nets = list(inputs)
    unused = list(inputs)
    for index in range(rng.randint(6, 14)):
        kind = rng.choice(('AND', 'NAND', 'OR', 'NOR', 'EXOR', 'EXNOR', 'BUF', 'INV', 'AND', 'NAND'))
        arity = 1 if kind in ('BUF', 'INV') else 2 if kind in ('EXOR', 'EXNOR') else rng.randint(2, 3)
        sources = []
        while len(sources) < arity:
            pool = unused if unused and rng.random() < 0.7 else nets
            source = rng.choice(pool)
            if source not in sources:
                sources.append(source)
            elif len(set(nets)) < arity:
                break
        if len(sources) < arity:
            continue
        for source in sources:
            if source in unused:
                unused.remove(source)
        name = f'g{index}'
        gates.append((name, kind, tuple(sources)))
        nets.append(name)
        unused.append(name)
    # Every PI is read; primary outputs are exactly the gates nobody reads (no PO fanout).
    for source in [net for net in unused if net in inputs]:
        name = f'u{source}'
        gates.append((name, 'BUF', (source,)))
        unused.remove(source)
        unused.append(name)
    outputs = [net for net in unused if net not in inputs]
    return inputs, gates, outputs


def write_circuit(path, inputs, gates, outputs):
    lines = [f'module fixture({",".join([*inputs, *outputs])});',
             f'input {",".join(inputs)};', f'output {",".join(outputs)};',
             f'wire {",".join([*inputs, *(name for name, _, _ in gates)])};']
    for index, (name, kind, sources) in enumerate(gates):
        cell = kind if kind in ('BUF', 'INV') else kind + str(len(sources))
        ports = [f'.{pin}({source})' for pin, source in zip(PINS, sources)]
        lines.append(f'{cell} G{index}({",".join([*ports, f".Z({name})"])});')
    path.write_text('\n'.join([*lines, 'endmodule', '']))


def gate_value(kind, bits):
    if kind in ('AND', 'NAND'):
        value = int(all(bits))
    elif kind in ('OR', 'NOR'):
        value = int(any(bits))
    elif kind in ('EXOR', 'EXNOR'):
        value = bits[0] ^ bits[1]
    else:
        value = bits[0]
    return 1 - value if kind in ('NAND', 'NOR', 'INV', 'EXNOR') else value


def evaluate(inputs, gates, outputs, vector, fault=None):
    """fault: (stem, None, value) or (source, (gate, pin_index), value)."""
    values = dict(zip(inputs, vector))
    if fault and fault[1] is None and fault[0] in values:
        values[fault[0]] = fault[2]
    for name, kind, sources in gates:
        bits = []
        for pin, source in enumerate(sources):
            bit = values[source]
            if fault and fault[1] == (name, pin):
                bit = fault[2]
            bits.append(bit)
        values[name] = gate_value(kind, bits)
        if fault and fault[1] is None and fault[0] == name:
            values[name] = fault[2]
    return tuple(values[output] for output in outputs)


def fault_events(inputs, gates, outputs):
    vectors = list(product((0, 1), repeat=len(inputs)))
    good = {vector: evaluate(inputs, gates, outputs, vector) for vector in vectors}
    readers = {}
    for name, _, sources in gates:
        for pin, source in enumerate(sources):
            readers.setdefault(source, []).append((name, pin))
    faults = {}
    for site in [*inputs, *(name for name, _, _ in gates)]:
        for value in (0, 1):
            faults[(site, f'sa{value}')] = (site, None, value)
        if len(readers.get(site, [])) > 1:  # fanout branches get their own faults
            for name, pin in readers[site]:
                for value in (0, 1):
                    faults[(f'{site}_{name}_{PINS[pin]}', f'sa{value}')] = (site, (name, pin), value)
    return {key: {v for v in vectors if evaluate(inputs, gates, outputs, v, fault) != good[v]}
            for key, fault in faults.items()}


def run(binary, directory, circuit, *extra):
    directory.mkdir()
    config = directory / 'run.set'
    config.write_text(f'-saf\n-net {circuit}\n-fdp {directory}/fdp.csv\n-log {directory}/time.log\n'
                      f'-cube {directory}/cubes\n-progress off\n' + '\n'.join(extra) + '\n')
    result = subprocess.run([str(binary), '-set', str(config)], capture_output=True, text=True,
                            timeout=60, env={k: v for k, v in os.environ.items()})
    assert result.returncode == 0, (directory, result.stdout, result.stderr)
    with (directory / 'fdp.csv').open() as stream:
        return {(r['net_name'], r['f_type']): r for r in csv.DictReader(stream)}


def completions(order, cube):
    free = [k for k, bit in enumerate(cube) if bit == 'X']
    for fill in product('01', repeat=len(free)):
        vector = list(cube)
        for k, bit in zip(free, fill):
            vector[k] = bit
        yield tuple(vector)


def verify(directory, inputs, events, rows, expect_complete, prime=True):
    order, blocks = read_cubes(directory / 'cubes')
    assert set(order) == set(inputs)
    position = {name: k for k, name in enumerate(order)}
    as_vector = lambda bits: tuple(int(bits[position[name]]) for name in inputs)
    checked = 0
    for key, row in rows.items():
        assert key in events, (directory, key)
        detect = events[key]
        if row['complete'] == '1':
            assert abs(Decimal(row['fdp']) - Decimal(len(detect)) / 2 ** len(inputs)) < Decimal('5e-11'), (directory, key)
        if row['rep_net_name'] != row['net_name'] or row['rep_f_type'] != row['f_type']:
            continue
        cubes = blocks.get(key)
        if cubes is None:
            assert not detect or row['complete'] != '1' or expect_complete is False, (directory, key)
            continue
        covered = set()
        for cube in cubes:
            vectors = {as_vector(v) for v in completions(order, cube)}
            assert vectors <= detect, (directory, key, cube, 'unsound cube')
            covered |= vectors
            for k, bit in enumerate(cube if prime else ''):
                if bit == 'X':
                    continue
                relaxed = cube[:k] + 'X' + cube[k + 1:]
                assert any(as_vector(v) not in detect for v in completions(order, relaxed)), \
                    (directory, key, cube, f'care bit {order[k]} is redundant')
            checked += 1
        if row['complete'] == '1':
            assert covered == detect, (directory, key)
    return checked


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--binary', type=Path, required=True)
    parser.add_argument('--debug', type=Path, required=True)
    parser.add_argument('--circuits', type=int, default=12)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix='fdp-core-') as temporary:
        root = Path(temporary)
        total = 0
        for binary in dict.fromkeys((args.binary.resolve(), args.debug.resolve())):
            for seed in range(args.circuits):
                inputs, gates, outputs = random_circuit(seed)
                circuit = root / f'c{seed}.v'
                write_circuit(circuit, inputs, gates, outputs)
                events = fault_events(inputs, gates, outputs)
                tag = f'{binary.name}_{seed}'
                core = run(binary, root / f'{tag}_core', circuit, '-dc_method core')
                assert set(core) == set(events), (seed, set(core) ^ set(events))
                assert all(row['complete'] in ('1', '') for row in core.values())
                total += verify(root / f'{tag}_core', inputs, events, core, True)
                xid = run(binary, root / f'{tag}_xid', circuit)
                assert {k: r['fdp'] for k, r in core.items()} == {k: r['fdp'] for k, r in xid.items()}, seed
                parallel = run(binary, root / f'{tag}_jobs', circuit, '-dc_method core', '-jobs 4')
                assert {k: r['fdp'] for k, r in parallel.items()} == {k: r['fdp'] for k, r in core.items()}, seed
                raw = run(binary, root / f'{tag}_raw', circuit, '-dc_method core_raw')
                assert {k: r['fdp'] for k, r in raw.items()} == {k: r['fdp'] for k, r in core.items()}, seed
                total += verify(root / f'{tag}_raw', inputs, events, raw, True, prime=False)
                limited = run(binary, root / f'{tag}_limit', circuit, '-dc_method core', '-limit 2',
                              '-cube_include_incomplete on')
                total += verify(root / f'{tag}_limit', inputs, events, limited, False)
        assert total > 0
        # CORE is SAF only: a TDF run must be refused.
        result = subprocess.run([str(args.binary.resolve()), '-tdf', '-dc_method', 'core', '-net', str(root / 'c0.v'),
                                 '-fdp', str(root / 'x.csv'), '-log', str(root / 'x.log')],
                                capture_output=True, text=True, timeout=20)
        assert result.returncode != 0
        bad = subprocess.run([str(args.binary.resolve()), '-dc_method', 'bogus', '-net', str(root / 'c0.v'),
                              '-fdp', str(root / 'y.csv'), '-log', str(root / 'y.log')],
                             capture_output=True, text=True, timeout=20)
        assert bad.returncode != 0 and 'xid|core|core_raw' in bad.stderr
    print(f'core_dc: {total} cubes checked')


if __name__ == '__main__':
    main()
