"""Print 'fresh=true' when prepare.py built a real library in this run.

Usage: python libraries_built.py <prepare.log>

prepare.py prints a header '[N/M](Location/name...): ' for every stage and
'BUILDING:' when the stage is built. Light stages that are fetched again on
every run, such as gas-preprocessor, do not count.
"""

import re
import sys

LIGHT = {'gas-preprocessor', 'patches'}
HEADER = re.compile(r'^\[\d+/\d+\]\((?:Libraries|ThirdParty)/([^)#]+)')


def main():
    stage = None
    built = set()
    with open(sys.argv[1], encoding='utf-8', errors='replace') as f:
        for line in f:
            match = HEADER.match(line)
            if match:
                stage = match.group(1)
            if stage and 'BUILDING:' in line:
                built.add(stage)
    heavy = sorted(built - LIGHT)
    if heavy:
        print('Built in this run: ' + ', '.join(heavy), file=sys.stderr)
        print('fresh=true')


if __name__ == '__main__':
    main()
