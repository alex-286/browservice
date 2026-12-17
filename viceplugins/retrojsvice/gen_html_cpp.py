#!/usr/bin/env python3

import os
import re

# A line "%-include FILE-%" is replaced by the contents of html/FILE, so that a long page can be
# kept in several files (such as the parts of main.html in html/main).
def readTemplate(filename):
    with open("html/" + filename) as fp:
        code = fp.read()
    return re.sub(
        r'^%-include ([^ ]+)-%\n',
        lambda match: readTemplate(match.group(1)),
        code,
        flags=re.MULTILINE
    )

print('#include "../src/html.hpp"')
print()
print('namespace retrojsvice {')

for filename in os.listdir("html"):
    if not filename.endswith(".html"):
        continue

    name = "".join(x.capitalize() for x in filename[:-5].split("_"))

    code = readTemplate(filename)

    code = re.sub(r'%-([a-zA-Z0-9]+)-%', r')DELIM" << data.\1 << R"DELIM(', code)

    print()
    print('void write{}HTML(ostream& out, const {}HTMLData& data) {{'.format(name, name))
    print('    out << R"DELIM(' + code + ')DELIM";')
    print('}')

print()
print('}')
