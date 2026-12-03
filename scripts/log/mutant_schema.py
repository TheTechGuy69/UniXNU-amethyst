"""Mutant schemata for check-gpu-chain: many mutants in ONE compiled program, chosen at run time by the environment variable CHAIN_MUTANT.

A mutant is (name, file, old, new): `old` occurs once in `file` and `new` replaces it. Compiling the whole translation unit once per mutant is the cost
this removes. For a mutant whose `old` lies inside the BODY of an ordinary free function the function is cloned with the change:

    <specifiers> R name(P p) {if (__builtin_expect(chain_mutant == N, 0)) return name__mN(p); ...original body...}
    <specifiers> R name__mN(P p) {...body with the change...}      <- directly after the original; a forward declaration sits before the original

so CHAIN_MUTANT=0 runs the real program (the dispatch is one load and a never-taken branch), CHAIN_MUTANT=N runs mutant N. Everything else (a changed
#define, a table, a global initializer, a member function, a template, a constexpr or variadic function, a function with default arguments, a deduced
return type, a macro-defined function, a body containing a preprocessor line) is a FALLBACK: a separate compile of the whole unit, as before.

Where the functions are: `clang++ -Xclang -ast-dump=json -fsyntax-only` (about 1 GB of JSON for this unit, read as a line stream: only top-level, namespace and
extern "C" FunctionDecls of our own files are ever parsed; the result is cached by content). If the schema unit does not compile, the error lines are mapped
to clones, those mutants become fallbacks, and it is compiled again (at most MAX_ROUNDS times)."""
import hashlib, json, os, re, subprocess, tempfile
from pathlib import Path

MAX_ROUNDS = 5
CONTAINERS = ('NamespaceDecl', 'LinkageSpecDecl')
INCLUDED = '"includedFrom": {'
HEADER = '#pragma once\n#include <stdlib.h>\nextern int chain_mutant;\n'
# appended to the main file of the schema unit: read before any static initializer (priority 101; the sanitizer runtime uses 1)
DEFINITION = ('\nint chain_mutant;\n__attribute__((constructor(101))) static void chain_mutant_init(void) '
              '{const char *e = getenv("CHAIN_MUTANT"); chain_mutant = e ? atoi(e) : 0;}\n')


# ---------------------------------------------------------------- the AST
def _plain(path):
    """A file name as the dump prints it ("./X.h", "X.cpp") -> its bare name, or None for an absolute (system) path."""
    return None if path.startswith('/') else os.path.normpath(path)


def _loc(d, st):
    """(file, offset, tokLen) of a plain location, None for a macro location or an empty one; `st` follows the dump's 'file printed only when it changes'."""
    if not d:
        return None
    if 'spellingLoc' in d or 'expansionLoc' in d:
        for k in ('spellingLoc', 'expansionLoc'):
            if 'file' in d[k]:
                st[0] = d[k]['file']
        return None
    if 'file' in d:
        st[0] = d['file']
    return (st[0], d['offset'], d.get('tokLen', 0)) if 'offset' in d else None


def _walk(node, st):   # every location of a small node, in print order, only to keep `st` right
    if isinstance(node, dict):
        if 'offset' in node or 'spellingLoc' in node:
            _loc(node, st)
        else:
            for v in node.values():
                _walk(v, st)
    elif isinstance(node, list):
        for v in node:
            _walk(v, st)


def analyze(node, start_file):
    """One FunctionDecl (parsed JSON) -> dict, or None when it has no body or is not in a plain file. `why` says why it can not be cloned."""
    st = [start_file]
    inner = node.get('inner', [])
    body = next((c for c in inner if c.get('kind') == 'CompoundStmt'), None)
    if body is None or node.get('isImplicit'):
        return None
    loc = _loc(node.get('loc'), st)
    rb = _loc(node.get('range', {}).get('begin'), st)
    re_ = _loc(node.get('range', {}).get('end'), st)
    params = []
    bb = be = None
    for c in inner:
        if c is body:
            bb = _loc(c.get('range', {}).get('begin'), st)
            be = _loc(c.get('range', {}).get('end'), st)
            break
        if c.get('kind') == 'ParmVarDecl':
            _loc(c.get('loc'), st)
            pb, pe = _loc(c.get('range', {}).get('begin'), st), _loc(c.get('range', {}).get('end'), st)
            # an unnamed parameter ((void *, unsigned): a callback's unused cookie) is named in the generated text, after its type: only a plain
            # `type` or `type *` (a function pointer or an array type has the name inside it)
            ins = pe[1] + pe[2] if pb and pe and pb[0] == pe[0] else None
            params.append((c.get('name'), c.get('type', {}).get('qualType', ''), 'init' in c, ins))
            continue
        _walk(c, st)
    fn = {'name': node.get('name', ''), 'void': node.get('type', {}).get('qualType', '').startswith('void ('), 'params': params, 'why': None}
    if not (loc and rb and re_ and bb and be) or len({loc[0], rb[0], bb[0], be[0]}) != 1 or _plain(loc[0]) is None:
        return None   # a function written by a macro, or one from a system header: no mutant site can be attributed to it
    fn.update(file=_plain(loc[0]), name_at=loc[1], start=rb[1], body_begin=bb[1], body_end=be[1])
    if node.get('variadic'):
        fn['why'] = 'variadic'
    elif node.get('constexpr') or node.get('consteval'):
        fn['why'] = 'constexpr'
    elif node.get('constinit'):
        fn['why'] = 'constinit'
    elif any(n is None and (ins is None or '(' in t or '[' in t) for n, t, _, ins in params):
        fn['why'] = 'unnamed parameter that cannot be named after its type'
    elif any(init for _, _, init, _ in params):
        fn['why'] = 'default argument'
    elif any('&&' in t for _, t, _, _ in params):
        fn['why'] = 'rvalue-reference parameter'
    return fn


def functions(lines, files):
    """Stream of the JSON dump's lines -> [analysed FunctionDecl of the plain files in `files`] (see analyze)."""
    it = iter(lines)
    st = {'file': '', 'prev': ''}
    out = []

    def note(line):   # a 'file' that is a location's own (not the one an includedFrom names) is the dump's current file from here on
        if '"file": "' in line and st['prev'] != INCLUDED:
            st['file'] = line.split('"')[3]
        st['prev'] = line.lstrip()

    def skip(pad):   # to the closing line of an element at this indentation, following the file state
        end = (pad + '}', pad + '},')
        for line in it:
            note(line)
            if line == end[0] or line == end[1]:
                return

    def elements(indent):
        pad = ' ' * indent
        for line in it:
            if line.lstrip().startswith(']'):
                return
            next(it)   # "id"
            kind = next(it).split('"')[3]
            if kind in CONTAINERS:
                header_end = ' ' * (indent + 2) + '"inner": ['
                has_inner = False
                for h in it:
                    note(h)
                    if h == header_end:
                        has_inner = True
                        break
                    if h == pad + '}' or h == pad + '},':
                        break
                if has_inner:
                    elements(indent + 4)
                    skip(pad)
                continue
            if kind != 'FunctionDecl':
                skip(pad)
                continue
            start_file = st['file']
            chunk = [line, '"id": 0,', f'"kind": "{kind}",']   # the two lines already read: only their content matters
            end = (pad + '}', pad + '},')
            for l in it:
                note(l)
                chunk.append(l)
                if l == end[0] or l == end[1]:
                    break
            # the file of the function's own location: the first offset's file line follows it, or the state from before the element
            at = next((i for i, l in enumerate(chunk) if '"offset":' in l), None)
            first = start_file
            if at is not None and at + 1 < len(chunk) and '"file": "' in chunk[at + 1]:
                first = chunk[at + 1].split('"')[3]
            if _plain(first) not in files:
                continue   # a system header (or a file we have no text of): its functions are not ours
            text = '\n'.join(chunk)
            node = json.loads(text[:-1] if text.endswith(',') else text)
            fn = analyze(node, start_file)
            if fn is not None and fn['file'] in files:
                out.append(fn)

    for line in it:   # the TranslationUnitDecl header, up to its "inner": [
        if line == '  "inner": [':
            break
    elements(4)
    return out


def dump_functions(compiler, flags, cwd, source, files):
    with tempfile.TemporaryFile('w+') as err:
        p = subprocess.Popen([compiler, *map(str, flags), '-Xclang', '-ast-dump=json', '-fsyntax-only', source], cwd=cwd, stdout=subprocess.PIPE,
                             stderr=err, text=True, errors='replace', bufsize=1 << 20)
        fns = functions((l.rstrip('\n') for l in p.stdout), set(files))
        if p.wait():
            err.seek(0)
            raise SystemExit(f'mutant_schema: the AST dump failed:\n{err.read()[-4000:]}')
    return fns


# ---------------------------------------------------------------- the plan
def plan(texts, mutants, fns):
    """Per mutant: ('schema', fn) or ('fallback', reason). texts = {file: text}; the site of each mutant must be unique (as must_replace demands)."""
    by_file = {}
    for f in fns:
        by_file.setdefault(f['file'], []).append(f)
    out = []
    for name, file, old, new in mutants:
        text = texts.get(file)
        if text is None or text.count(old) != 1:
            out.append(('fallback', f'site not unique in {file}: {0 if text is None else text.count(old)} found'))
            continue
        pos = text.index(old)
        fn = next((f for f in by_file.get(file, []) if f['body_begin'] < pos and pos + len(old) <= f['body_end']), None)
        if fn is None:
            line = text[text.rfind('\n', 0, pos) + 1:pos + len(old)]
            out.append(('fallback', 'a #define' if line.lstrip().startswith('#define') or '#define' in old else
                        'outside a free function body (table, global initializer, member function, template, macro)'))
            continue
        why = fn['why']
        body = text[fn['body_begin']:fn['body_end'] + 1]
        header = text[fn['start']:fn['body_begin']]
        if not why and re.search(r'\bauto\b', header):
            why = 'deduced return type'
        elif not why and re.search(r'(?m)^[ \t]*#', body):
            why = 'preprocessor line in the body'
        elif not why and not (fn['start'] <= fn['name_at'] < fn['body_begin']):
            why = 'name outside the declaration'
        out.append(('fallback', f"function {fn['name']}: {why}") if why else ('schema', fn))
    return out


def generate(texts, mutants, decisions, main_file):
    """New texts with the clones of every 'schema' mutant (numbered by position in `mutants` + 1), the header text and the markers' tags.
    Returns (texts, header, tags): tags = {number: (file, function key)} for the error mapping."""
    edits = {}   # file -> [(pos, order, text)]
    funcs = {}   # (file, start) -> [mutant numbers]
    tags = {}
    for i, ((name, file, old, new), (kind, fn)) in enumerate(zip(mutants, decisions)):
        if kind != 'schema':
            continue
        n = i + 1
        text = texts[file]
        pos = text.index(old)
        header = text[fn['start']:fn['body_begin']]
        names = [p[0] or f'chain_p{k}' for k, p in enumerate(fn['params'])]
        e = edits.setdefault(file, [])
        if (file, fn['start']) not in funcs:   # the unnamed parameters get their names in the original too (once per function)
            e += [(p[3], 0, f' chain_p{k}') for k, p in enumerate(fn['params']) if p[0] is None]
        for k in reversed(range(len(fn['params']))):   # the same in the header the clone and its forward declaration copy
            if fn['params'][k][0] is None:
                rel = fn['params'][k][3] - fn['start']
                header = header[:rel] + f' chain_p{k}' + header[rel:]
        at = fn['name_at'] - fn['start']
        clone_header = header[:at] + f"{fn['name']}__m{n}" + header[at + len(fn['name']):]
        body = text[fn['body_begin']:pos] + new + text[pos + len(old):fn['body_end'] + 1]
        call = f"{fn['name']}__m{n}({', '.join(names)})"
        dispatch = f"if (__builtin_expect(chain_mutant == {n}, 0)) " + (f'{{{call}; return;}}' if fn['void'] else f'return {call};')
        fwd = clone_header + (';' if '//' not in header.rsplit('\n', 1)[-1] else '\n;')
        e.append((fn['start'], 0, f'/*F{n}*/{fwd}/*FE{n}*/'))
        e.append((fn['body_begin'] + 1, 1, f'/*D{n}*/{dispatch}/*DE{n}*/'))
        e.append((fn['body_end'] + 1, 2, f'\n/*CB{n}*/{clone_header}{body}/*CE{n}*/\n'))
        funcs.setdefault((file, fn['start']), []).append(n)
        tags[n] = (file, fn['start'])
    out = dict(texts)
    for file, e in edits.items():
        t = texts[file]
        pieces, last = [], 0
        for pos, order, s in sorted(e):
            pieces += [t[last:pos], s]
            last = pos
        pieces.append(t[last:])
        out[file] = ''.join(pieces)
    out[main_file] = out[main_file] + DEFINITION
    return out, HEADER, {'tags': tags, 'funcs': funcs}


def blame(stderr, texts, info):
    """Compiler error lines -> the set of mutant numbers to give up: the clone an error is in, or every mutant of the function whose forward
    declaration or dispatch is. An error elsewhere returns None (the schema unit itself is broken)."""
    spans = {}   # file -> [(first line, last line, numbers)]
    for file, text in texts.items():
        for tag, whole in (('CB', 'CE'), ('F', 'FE'), ('D', 'DE')):
            for m in re.finditer(rf'/\*{tag}(\d+)\*/', text):
                n = int(m.group(1))
                e = text.index(f'/*{whole}{n}*/', m.end())
                a, b = text.count('\n', 0, m.start()) + 1, text.count('\n', 0, e) + 1
                spans.setdefault(file, []).append((a, b, n if tag == 'CB' else tuple(info['funcs'][info['tags'][n]])))
    drop, other = set(), False
    for m in re.finditer(r'^([^\s:][^:]*):(\d+):\d+: (?:fatal )?error:', stderr, re.M):
        file, line = os.path.normpath(m.group(1)), int(m.group(2))
        hit = [n for a, b, n in spans.get(file, []) if a <= line <= b]
        if not hit:
            other = True
        for n in hit:
            drop.update(n if isinstance(n, tuple) else (n,))
    return None if other or not drop else drop


def schematize(texts, mutants, flags, entry, main_file, ast_dir, schema_dir, compiler='clang++', cache=None, write=None):
    """The whole job. `ast_dir` and `schema_dir` are empty sibling directories of the include directories the flags name relatively.
    `write(dir, texts, header)` puts the files in; the default writes every text and chain_mutant.h.
    Returns {'texts','header','schematized': {number}, 'fallback': {number: reason}, 'rounds'}; schema_dir holds the final sources."""
    write = write or default_write
    files = set(texts)
    key = hashlib.sha256(json.dumps([flags, sorted(texts.items()), entry]).encode()).hexdigest()
    fns = None
    if cache is not None and cache.enabled:
        data = cache.load('ast', key)
        fns = json.loads(data) if data else None
    if fns is None:
        write(ast_dir, texts, None)
        fns = dump_functions(compiler, flags, ast_dir, entry, files)
        if cache is not None:
            cache.save('ast', key, json.dumps(fns).encode())
    decisions = plan(texts, mutants, fns)
    for _ in range(MAX_ROUNDS):
        new, header, info = generate(texts, mutants, decisions, main_file)
        write(schema_dir, new, header)
        r = subprocess.run([compiler, *map(str, flags), '-include', 'chain_mutant.h', '-fsyntax-only', entry], cwd=schema_dir, capture_output=True, text=True,
                           errors='replace')
        if r.returncode == 0:
            break
        drop = blame(r.stderr, new, info)
        if drop is None:   # not the clones: give the whole schema up (every mutant is compiled alone)
            decisions = [('fallback', 'the schema unit does not compile: ' + next((l for l in r.stderr.splitlines() if 'error:' in l), '?')[:160])
                         if d[0] == 'schema' else d for d in decisions]
            continue
        first = next((l for l in r.stderr.splitlines() if 'error:' in l), '?')[:160]
        decisions = [('fallback', f'clone does not compile ({first})') if d[0] == 'schema' and i + 1 in drop else d for i, d in enumerate(decisions)]
    else:
        raise SystemExit('mutant_schema: the schema unit still does not compile after the fallbacks: ' + r.stderr[-1500:])
    schema = {i + 1 for i, d in enumerate(decisions) if d[0] == 'schema'}
    return {'texts': new, 'header': header, 'schematized': schema,
            'fallback': {i + 1: d[1] for i, d in enumerate(decisions) if d[0] != 'schema'}}


def default_write(directory, texts, header):
    d = Path(directory)
    for name, text in texts.items():
        (d / name).write_text(text)
    if header is not None:
        (d / 'chain_mutant.h').write_text(header)
