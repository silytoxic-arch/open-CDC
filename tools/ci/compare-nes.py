#!/usr/bin/env python3
"""Compare portable CDC path semantics from the two pinned NES CI reports."""
import collections
import json
import sys
from pathlib import Path

FIELDS = ('fingerprint', 'sourceRegister', 'destinationRegister', 'sourceClock',
          'destinationClock', 'pin', 'width', 'status', 'synchronizerStatus')


def signatures(report):
    return collections.Counter(
        json.dumps({key: path[key] for key in FIELDS}, sort_keys=True)
        for path in report['cdc']['paths'])


def main():
    left, right = (json.loads(Path(arg).read_text()) for arg in sys.argv[1:])
    assert left['cdcAnalysisAvailable'] and right['cdcAnalysisAvailable']
    a, b = signatures(left), signatures(right)
    differences = {
        'leftStats': left['cdc']['stats'], 'rightStats': right['cdc']['stats'],
        'leftOnly': [dict(json.loads(row), occurrences=n) for row, n in sorted((a-b).items())],
        'rightOnly': [dict(json.loads(row), occurrences=n) for row, n in sorted((b-a).items())],
    }
    print(json.dumps(differences, indent=2, sort_keys=True))
    if a != b or differences['leftStats'] != differences['rightStats']:
        raise SystemExit('NES CDC semantics differ between platforms; inspect the path differences above')
    print('NES CDC path semantics match across platforms')


if __name__ == '__main__':
    main()
