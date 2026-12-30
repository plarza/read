#!/usr/bin/env python3
"""Packs hyphenation patterns into page/hyphens.bin: hyphens.py <folder of hyph-*.pat.txt and hyph-*.hyp.txt>.

A pattern is some letters with a digit wherever one matters between them; of all that fit a word the highest digit at a place counts, and an odd one is a place to break.
The file, all numbers little-endian:
  "hyph", how many languages; for each its code (8 bytes) and where its part begins
  a part: how many letters, digits, bytes of those, nodes, and bits a node has for its digits; the letters (2 bytes each, sorted, even in number); where each digits' bytes
  begin (2 bytes each, even in number); the nodes (4 bytes each); the digits' bytes
  A letter's number is its place. Nodes stand in lists, one for each set of letters that can come next, alike ones once, each at an even place. The first has every letter.
  node: letter (6 bits), 1 if it is its list's last (1), which digits (so many bits; 0: none), half the place of the list of what can follow (the rest; 0: nothing)
  digits: how far from the end of the pattern the first stands, how many, and each a byte
"""
import os, struct, sys

LANGUAGES = {'ca': 'ca', 'da': 'da', 'de': 'de-1996', 'el': 'el-monoton', 'en': 'en-us', 'en-gb': 'en-gb', 'es': 'es', 'fi': 'fi', 'fr': 'fr', 'hr': 'hr', 'hu': 'hu', 'it': 'it', 'nb': 'nb', 'nl': 'nl',
             'pl': 'pl', 'pt': 'pt', 'ro': 'ro', 'ru': 'ru', 'sv': 'sv', 'uk': 'uk'}


def patterns(folder, name):
    for pattern in open(os.path.join(folder, f'hyph-{name}.pat.txt'), encoding='utf-8').read().split():
        letters, digits = '', [0]
        for c in pattern:
            if c.isdigit(): digits[-1] = int(c)
            else: letters += c; digits.append(0)
        yield letters, digits
    path = os.path.join(folder, f'hyph-{name}.hyp.txt')
    if not os.path.exists(path): return
    # A word that is an exception is a pattern of all of it, stronger than any other.
    for word in open(path, encoding='utf-8').read().split():
        letters, digits = '.', [0, 14]
        for c in word:
            if c == '-': digits[-1] = 15
            else: letters += c; digits.append(14)
        yield letters + '.', digits + [0]


def pack(folder, name):
    root, alphabet = {}, set()
    for letters, digits in patterns(folder, name):
        at = root
        for c in letters:
            alphabet.add(c)
            node = at.setdefault(c, [None, {}])
            at = node[1]
        node[0] = digits
    alphabet = sorted(alphabet)
    assert len(alphabet) <= 64 and all(ord(c) < 0x10000 for c in alphabet)
    values, texts, starts, nodes, lists = bytearray(), {}, [0], [], {}

    def value(digits):
        if not digits or not any(digits): return 0
        first = next(i for i, d in enumerate(digits) if d)
        last = max(i for i, d in enumerate(digits) if d)
        text = bytes([len(digits) - first, last - first + 1]) + bytes(digits[first:last + 1])
        if text not in texts:
            texts[text] = len(starts)
            starts.append(len(values))
            values.extend(text)
        return texts[text]

    def lay(items):  # where the list is
        key = tuple(items)
        if key not in lists:
            if len(nodes) % 2: nodes.append((0, 1, 0, 0))
            lists[key] = len(nodes)
            nodes.extend((letter, k == len(items) - 1, digits, child // 2) for k, (letter, digits, child) in enumerate(items))
        return lists[key]

    def walk(at): return lay([(k, value(at[c][0]), walk(at[c][1]) if at[c][1] else 0) for k, c in enumerate(alphabet) if c in at])
    nodes.extend([(0, 0, 0, 0)] * len(alphabet))
    for k, c in enumerate(alphabet):
        its = root.get(c, [None, {}])
        nodes[k] = (k, k == len(alphabet) - 1, value(its[0]), walk(its[1]) // 2 if its[1] else 0)
    bits = len(starts).bit_length()
    assert 7 + bits + max(n[3] for n in nodes).bit_length() <= 32
    letters = [ord(c) for c in alphabet]
    if len(letters) % 2: letters.append(0xFFFF)
    if len(starts) % 2: starts.append(0)
    while len(values) % 4: values.append(0)
    packed = [letter | last << 6 | digits << 7 | child << 7 + bits for letter, last, digits, child in nodes]
    return struct.pack('<5I', len(letters), len(starts), len(values), len(nodes), bits) + struct.pack(f'<{len(letters)}H', *letters) + struct.pack(f'<{len(starts)}H', *starts) + struct.pack(f'<{len(nodes)}I', *packed) + bytes(values)


parts = {code: pack(sys.argv[1], name) for code, name in LANGUAGES.items()}
at = 8 + 12 * len(parts)
head, body = struct.pack('<4sI', b'hyph', len(parts)), b''
for code, part in parts.items():
    head += struct.pack('<8sI', code.encode(), at + len(body))
    body += part
    print(code, len(part))
out = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'page', 'hyphens.bin')
open(out, 'wb').write(head + body)
print(len(head + body))
