#!/usr/bin/env python3
"""-isop を実行ファイル経由で確認する。

保存したキューブを全入力の真理値表に展開し、独立にISOPの積項数が成り立つ範囲に入るか調べる。
  最小被覆の積項数 <= isop_cnt <= 保存キューブ数
-isop 未指定では結果CSVを作らないこと、-test_cube なしの指定がエラーになることも確認する。
"""
import argparse
import csv
from itertools import combinations, product
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SAF_CIRCUIT = ROOT / 'input/circuit/saf/c17a.v'
TDF_CIRCUIT = ROOT / 'input/circuit/tdf/s27.v'


def minterms(cube):
    """'0/1/X' の文字列が表す入力ベクトルの集合。"""
    choices = ['01' if c == 'X' else c for c in cube]
    return {''.join(bits) for bits in product(*choices)}


def minimum_cover(on_set, n_inputs):
    """素項だけから、on_set を覆う最小の本数を求める（全入力が少ないので総当たり）。"""
    implicants = [c for c in map(''.join, product('01X', repeat=n_inputs)) if minterms(c) <= on_set]
    primes = [c for c in implicants
              if not any(l != 'X' and c[:i] + 'X' + c[i + 1:] in implicants for i, l in enumerate(c))]
    for size in range(1, len(primes) + 1):
        for chosen in combinations(primes, size):
            if set().union(*(minterms(c) for c in chosen)) == on_set:
                return size
    raise AssertionError('on-set is not coverable')


def read_cube_file(path):
    lines = path.read_text().splitlines()
    name, fault_type = lines[0].split('\t')
    return (name, fault_type), lines[1] == 'complete', lines[2:]


def check_isop(directory, n_inputs):
    fdp = {(r['net_name'], r['f_type']): r for r in csv.DictReader((directory / 'fdp.csv').open())}
    rows = {(r['net_name'], r['f_type']): r
            for r in csv.DictReader((directory / 'fdp_isop.csv').open())}
    files = [read_cube_file(p) for p in sorted((directory / 'cube').glob('*_cube.txt'))]
    assert files and set(rows) == {key for key, _, _ in files}, (set(rows), len(files))
    for key, complete, cubes in files:
        row = rows[key]
        assert int(row['cube_cnt']) == len(cubes) == int(fdp[key]['cube_cnt']), key
        assert row['complete'] == ('1' if complete else '0') == fdp[key]['complete'], key
        assert int(row['cube_lit']) == sum(c != 'X' for cube in cubes for c in cube), key
        on_set = set().union(*(minterms(cube) for cube in cubes))
        assert minimum_cover(on_set, n_inputs) <= int(row['isop_cnt']) <= len(cubes), (key, row)
        assert int(row['isop_lit']) <= int(row['cube_lit']), (key, row)


def run(binary, directory, *extra, model='-saf', circuit=SAF_CIRCUIT):
    directory.mkdir(parents=True, exist_ok=True)
    command = [str(binary), model, '-net', str(circuit), '-fdp', str(directory / 'fdp.csv'),
               '-log', str(directory / 'log.txt'), '-progress', 'off', *extra]
    result = subprocess.run(command, capture_output=True, text=True, timeout=60)
    return result, result.stdout + result.stderr


def check_binary(binary, output):
    # 未指定: 結果CSVを作らない。
    result, _ = run(binary, output / 'off', '-test_cube', str(output / 'off/cube'))
    assert result.returncode == 0 and not (output / 'off/fdp_isop.csv').exists()

    # SAF（PI 5本）: 完了故障のみ・未完了も含める場合（-limit 1 で未完了を作る）。
    for label, extra in (('saf', ()), ('incomplete', ('-limit', '1', '-cube_include_incomplete', 'on'))):
        directory = output / label
        result, text = run(binary, directory, '-test_cube', str(directory / 'cube'), '-isop', *extra)
        assert result.returncode == 0 and 'ISOP >>' in text, text
        check_isop(directory, 5)
    assert '0' in {r['complete'] for r in csv.DictReader((output / 'incomplete/fdp_isop.csv').open())}

    # 同じ出力先で再実行しても、管理外のコピーを重複集計しない。
    directory = output / 'saf'
    csv_path = directory / 'fdp_isop.csv'
    expected = csv_path.read_bytes()
    backup = directory / 'cube/backup_cube.txt'
    shutil.copyfile(directory / 'cube/a_sa1_cube.txt', backup)
    result, text = run(binary, directory, '-test_cube', str(directory / 'cube'), '-isop')
    assert result.returncode == 0 and 'ISOP >>' in text, text
    assert backup.exists() and csv_path.read_bytes() == expected, text

    # TDF（PI 4本 + DFF 3個 = 7）。
    run(binary, output / 'tdf', '-test_cube', str(output / 'tdf/cube'), '-isop',
        model='-tdf', circuit=TDF_CIRCUIT)
    check_isop(output / 'tdf', 7)

    # -test_cube なしはFDP計算の前にエラー終了する。
    result, text = run(binary, output / 'no_cube', '-isop')
    assert result.returncode == 1 and 'COMMAND ERROR: -isop requires -test_cube' in text, text
    assert not (output / 'no_cube/fdp.csv').exists()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--binary', required=True, type=Path)
    parser.add_argument('--debug', type=Path)
    args = parser.parse_args()
    root = Path(tempfile.mkdtemp(prefix='isop_check_'))
    try:
        for label, binary in (('release', args.binary), ('debug', args.debug)):
            if binary:
                check_binary(binary.resolve(), root / label)
    finally:
        shutil.rmtree(root)
    print('isop_check: ok')


if __name__ == '__main__':
    main()
