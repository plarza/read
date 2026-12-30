"""key.py FILE PREPROCESSED FLAGS... : a name for what is compiled: the file, all that its headers say and it uses, and how. A function that is declared and never named again counts for nothing, so that a new
one in a header everybody reads makes nobody's file new."""
import collections, hashlib, re, sys
text = re.sub(r'^#(?: \d+ .*| *line .*)?\n|^[ \t]*\n', '', open(sys.argv[2], errors='replace').read(), flags=re.M)
if len(text) < 1 << 21:
    names = collections.Counter(re.findall(r'[A-Za-z_]\w*', text))
    one = re.compile(r'^(?:extern )?[A-Za-z_][\w \*]*?\b([A-Za-z_]\w*)\([^{}]*\)[^{}()]*;$')
    keep = []
    for line in text.split('\n'):
        m = one.match(line)
        if not (m and names[m[1]] == 1): keep.append(line)
    text = '\n'.join(keep)
h = hashlib.sha256(open(sys.argv[1], 'rb').read())
h.update(text.encode()), h.update(' '.join(sys.argv[3:]).encode())
print(h.hexdigest()[:40])
