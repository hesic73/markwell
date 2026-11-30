#!/usr/bin/env python3
"""Writes a Markdown document for benchmarking the editor.

    python3 gen.py SECTIONS OUT.md [--no-math]

Each section is about 560 bytes: a heading, a paragraph with inline markup
and math, a list, a code fence, a display formula and a table. 100 sections
make a ~55 KB file, 1000 about 556 KB and 5000 about 2.8 MB (~30k blocks).
"""
import sys

args = [a for a in sys.argv[1:] if not a.startswith("--")]
math = "--no-math" not in sys.argv
if len(args) != 2:
    sys.exit(__doc__)
n = int(args[0])
out = []
for i in range(n):
    out.append(f"## Section {i}\n")
    inline = f"$a_{i}^2+b^2=c^2$" if math else "a squared"
    out.append(f"Some **bold** text with *emph*, `code`, a [link](http://x.com/{i}) and math {inline} here. " * 3 + "\n")
    out.append("- item one\n- item two with " + ("$\\alpha$" if math else "alpha") + "\n- [ ] task\n")
    out.append("```python\ndef f(x):\n    return x*2  # comment\n```\n")
    if math:
        out.append("$$\n\\int_0^\\infty e^{-x^2}\\,dx=\\frac{\\sqrt{\\pi}}{2}\\quad \\begin{pmatrix}a&b\\\\c&d\\end{pmatrix}\n$$\n")
    out.append("| a | b | c |\n|---|---|---|\n| 1 | 2 | 3 |\n")
with open(args[1], "w") as f:
    f.write("\n".join(out))
