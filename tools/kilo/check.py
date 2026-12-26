# The checks behind check.sh: kilo_host is the editor built for the host, cases the directory of key scripts.
import os, random, re, shutil, subprocess, sys

kilo, cases, work = sys.argv[1:4]
sample = os.path.join(cases, 'sample.lua')
sample_text = open(sample, 'rb').read()
update = bool(os.environ.get('UPDATE'))
failures = []

def fail(what):
    failures.append(what)
    print('FAIL:', what)

def run(keys, start=True, name='work.lua', **env):
    """Edits a copy of the sample (or a new file) with a key script; gives status, saved file, screen, terminal bytes, stderr."""
    d = os.path.join(work, 'run')
    shutil.rmtree(d, ignore_errors=True)
    os.mkdir(d)
    if start:
        shutil.copy(sample, os.path.join(d, 'work.lua'))
    for path, data in env.pop('files', {}).items():
        with open(os.path.join(d, path), 'wb') as f:
            f.write(data)
    if env.pop('KEEP_RECOVERY', False):
        open(os.path.join(d,'work.lua.~tmp'), 'wb').write(b'recover')
    with open(os.path.join(d, 'keys'), 'w') as f:
        f.write(keys)
    full = dict(os.environ, KILO_RAW='raw', KILO_SCREEN='screen', **{k: str(v) for k, v in env.items()})
    r = subprocess.run([kilo, name, 'keys'], cwd=d, capture_output=True, env=full)
    def read(name):
        path = os.path.join(d, name)
        return open(path, 'rb').read() if os.path.exists(path) else None
    return r.returncode, read('work.lua'), read('screen'), read('raw') or b'', r.stderr.decode(errors='replace')

def beside():
    """The copy a save writes next to the file, if the last run left one."""
    path = os.path.join(work, 'run', 'work.lua.~tmp')
    return open(path, 'rb').read() if os.path.exists(path) else None

def peak(err):
    return int(re.search(r'heap peak (\d+) bytes in (\d+)', err).group(1))

def allocations(err):
    return int(re.search(r'heap peak (\d+) bytes in (\d+)', err).group(2))

# 1. each case leaves the file and the screen it is expected to
names = sorted(n[:-5] for n in os.listdir(cases) if n.endswith('.keys'))
scripts = {n: open(os.path.join(cases, n + '.keys')).read() for n in names}
# these two start without the sample: one on a file that does not exist yet, one with no name at all
how = {n: {'start': n not in ('type', 'saveas'), 'name': '' if n == 'saveas' else 'work.lua'} for n in names}
for n in names:
    status, saved, screen, _, err = run(scripts[n], **how[n])
    if status != 0:
        fail('%s: exit %d\n%s' % (n, status, err[:2000]))
        continue
    for ext, got in (('saved', saved), ('screen', screen)):
        path = os.path.join(cases, n + '.' + ext)
        if update:
            open(path, 'wb').write(got)
        elif not os.path.exists(path) or open(path, 'rb').read() != got:
            fail('%s: the %s is not what %s expects' % (n, ext, os.path.basename(path)))
print('cases: %d run' % len(names))

# Expected behaviour, including the instant the countdown reaches zero.
def exit_case(keys, expected, **opts):
    code, data, screen, raw, err = run(keys, start=False, STRICT_KEYS=1, **opts)
    if code or data != expected or b'Unsaved' not in raw:
        fail('exit %s got %r (%s)' % (keys,data,err[:160]))
    return raw

exit_case('a<ESC><MS*4999>x',None)
for ms in [5000,5001]:
    exit_case('a<ESC><MS*%d>x<F2><ESC><ESC>'%ms,b'ax\n')
exit_case('a<ESC><WAKE>x<F2><ESC><ESC>',b'ax\n')
exit_case('a<ESC><ENTER><ESC>b<ESC><F2>',b'ab\n')
exit_case('a<ESC>xq<ESC><F2>',b'aq\n',HOLD_X=1)
exit_case('a<ESC><F2><ESC><ESC>x',None,KILO_DISK=0)
exit_case('a<ESC><ESC>b<F2><MS*1499><ESC>c<ESC><F2>',b'abc\n')
exit_case('a<F2><MS*1500>b<ESC><F2>',b'ab\n')
exit_case('a<F3><ESC>b<F4><ESC>c<ESC><F2>',b'abc\n')
print('PASS editor decisions, timeout, wake, held X, save error, one Esc per level')


# F5 must run unsaved edits even with no room on disk or no filename.
for file in ('work.lua', ''):
    status,saved,_,raw,err=run('6 * 7<F5> <ESC><ESC>x',start=False,name=file,KILO_DISK=0)
    ran=os.path.join(work,'run','ran.lua')
    if status or saved is not None or not os.path.exists(ran) or open(ran,'rb').read()!=b'6 * 7\n':
        fail('F5 requires no file: %s %s' % (file,err[:200]))
    if b'Unsaved' not in raw:
        fail('F5 cleared dirty state')
status,saved,_,raw,err=run('x = 42<ENTER><F5> <ESC><ESC>x',KILO_DISK=0)
if saved!=sample_text or open(os.path.join(work,'run','ran.lua'),'rb').read()!=b'x = 42\n'+sample_text:
    fail('F5 changed the saved file or ran stale text')
print('F5 runs from memory and protects the original')

status, saved, _, raw, err = run('#!picolua<ENTER><ENTER>x = 42<F5> <ESC><ESC>x', start=False)
if status or open(os.path.join(work,'run','ran.lua'),'rb').read() != b'\n\nx = 42\n':
    fail('F5 line numbers with shebang and blank lines')

def drafts():
    folder = os.path.join(work, 'run')
    return {f: open(os.path.join(folder, f), 'rb').read() for f in os.listdir(folder) if f.startswith('~')}

# CUT ends the session without an explicit discard.
first, second = '~f5-01.lua', '~f5-02.lua'
status, saved, _, _, _ = run('<F5><CUT>')
if status or saved != sample_text or drafts():
    fail('F5 wrote a copy without any edits')
status, saved, _, _, _ = run('a=1<F5> <F5> x<CUT>', start=False, name='')
if status or saved is not None or drafts() != {first: b'a=1\n'}:
    fail('F5 did not keep just the last run after interruption')
status, saved, _, _, _ = run('a<F5> b<F5><CUT>', start=False)
if status or drafts() != {second: b'ab\n'}:
    fail('F5 did not replace its own recovery copy')
status, _, _, _, _ = run('a<F5> b<F5><CUT>', start=False, KILO_DISK=2)
if status or drafts() != {first: b'a\n'} or open(os.path.join(work, 'run', 'ran.lua'), 'rb').read() != b'ab\n':
    fail('a full card lost the previous copy or ran stale text')
status, _, _, _, _ = run('a<F5><CUT>', start=False, name='', KILO_NOCARD=1)
if status or drafts() or open(os.path.join(work, 'run', 'ran.lua'), 'rb').read() != b'a\n':
    fail('F5 cannot run without a card')

others = {'~tmp.lua': b'old', first: b'other session', second + '.~tmp': b'interrupted'}
status, saved, _, raw, _ = run('a<F5> <F2><ESC><ESC>', start=False, files=others)
if status or saved != b'a\n' or drafts() != others or b'Recovery: /~f5-03.lua' not in raw:
    fail('F2 removed a foreign copy or kept its own')
status, _, _, _, _ = run('a<F5> <F2>demo.lua<ENTER><CUT>', start=False, name='')
if status or drafts() or open(os.path.join(work, 'run', 'demo.lua'), 'rb').read() != b'a\n':
    fail('Save As kept the draft or lost the edits')
status, _, _, _, _ = run('a<F5> <F2><ESC><CUT>', start=False, name='')
if status or drafts() != {first: b'a\n'}:
    fail('cancelling Save As discarded recovery')
status, saved, _, _, _ = run('a<F5> <F2><CUT>', KEEP_RECOVERY=True)
if status or saved != sample_text or beside() != b'recover' or drafts() != {first: b'a' + sample_text}:
    fail('failed F2 lost the F5 copy or the interrupted save')
status, _, _, _, _ = run('a<F5> <ESC><ESC>x', start=False)
if status or drafts():
    fail('Explicit discard kept the draft')
status, _, _, _, _ = run('a<F5><CUT>', start=False, name='/~F5-01.LUA')
if status or drafts() != {second: b'a\n'}:
    fail('F5 took the name reserved for the original')
for action, expected in [('swap', b'a\n'), ('edit', b'X\n')]:
    status, _, _, _, _ = run('a<F5> <F2><ESC><ESC>', start=False, KILO_RUN=action)
    if status or drafts() != {first: expected}:
        fail('F2 removed a copy after a card swap or script edit')
print('F5 recovery, collisions, interruption, save and discard checked')

# Check the actual terminal colour of each token, including on an unnamed buffer.
tokens = [
    [('draw', 'g'), ('.circle(', '.'), ('colors', 'g'), ('.', '.'), ('cyan', 'a'), (')', '.')],
    [('N_MAX', 'a'), (' ', '.'), ('=', 'o'), (' ', '.'), ('2.5', 'r'), (' ', '.'), ('+', 'o'), (' ', '.'), ('#', 'o'), ('tbl', '.')],
    [('keys', 'g'), ('.', '.'), ('enter', 'a'), (' ', '.'), ('~=', 'o'), (' ', '.'), ('keys', 'g'), ('.wait()', '.')],
    [('colors', 'g'), ('.fromRGB(', '.'), ('0', 'r'), (')', '.'), (' ', '.'), ('-- cyan +', 'c')],
    [('name ', '.'), ('=', 'o'), (' ', '.'), ('"a+b"', 'm'), (' ', '.'), ('..', 'o'), (' ', '.'), ('value', '.')],
    [('--[[ X + colors.cyan ]]', 'c')],
]
for filename in ('', 'TEST.LUA'):
    script='<ENTER>'.join(''.join(word for word, _ in row) for row in tokens)
    status, _, screen, _, _ = run(script+'<ESC>x', start=False, name=filename)
    lines = screen.decode().splitlines()
    for i, row in enumerate(tokens):
        tints = ''.join(colour * len(word) for word, colour in row).rstrip('.')
        if status or lines[i] != ''.join(word for word, _ in row) or lines[40+i] != tints:
            fail(f'colours {filename!r}, line {i+1}: {lines[40+i]!r}, expected {tints!r}')
print('syntax colours checked in named and unsaved buffers')

status, saved, _, raw, err = run('X<F2><ESC><ESC>x', KEEP_RECOVERY=True)
if status or saved != sample_text or beside() != b'recover':
    fail('F2 overwrote an interrupted save')
print('F2 protects pre-existing recovery file')

# A rejected Save As must not bind the buffer to the existing file.
status, saved, _, raw, err = run('draft<F2>work.lua<ENTER><F2><ESC><ESC><ESC>x', name='')
if status or saved != sample_text or beside() is not None or b'Name taken' not in raw or b'Unsaved' not in raw:
    fail('F2 replaced an existing file or lost the unnamed buffer')
status, saved, _, raw, err = run('draft<F2>work.lua<ENTER><F2>new.lua<ENTER>!<F2><ESC><ESC>', name='')
new = os.path.join(work, 'run', 'new.lua')
if status or saved != sample_text or not os.path.isfile(new) or open(new, 'rb').read() != b'draft!\n':
    fail('F2 did not retry under a free name and then update that file')
print('F2 protects existing names and allows retry')

# 2. a file too big for the heap is refused, and is left alone
status, saved, _, _, err = run('<ESC>', KILO_HEAP=2000)
if status != 2 or 'not enough memory' not in err or saved != sample_text:
    fail('a file that does not fit: exit %d, %s' % (status, err.strip()))

status, _, _, _, err = run('<ESC>')
loaded = peak(err)

# 3. typing until the heap is spent loses nothing, says so, and can still be saved
status, saved, _, raw, err = run('<DOWN*5>' + '~' * 3000 + '<F2><ESC><ESC>', KILO_HEAP=loaded + 600)
typed = (saved or b'').count(b'~')
if status != 0 or saved is None or saved.replace(b'~', b'') != sample_text or not 0 < typed < 3000 or b'Out of memory' not in raw:
    fail('typing until memory runs out: exit %d, %d typed\n%s' % (status, typed, err[:2000]))

# 4. a cut that cannot be copied removes nothing
status, saved, _, raw, err = run('<F4><DOWN*60><C-x><F2><ESC><ESC>', KILO_HEAP=loaded + 300)
if status != 0 or saved != sample_text or b'Out of memory' not in raw:
    fail('a cut with no room for the copy: exit %d\n%s' % (status, err[:2000]))

# 5. pasting until the heap is spent stops there
status, saved, _, raw, err = run('<F4><DOWN*10><C-c>' + '<C-v>' * 200 + '<F2><ESC><ESC>', KILO_HEAP=loaded + 6000)
if status != 0 or saved is None or len(saved) <= len(sample_text) or b'Out of memory' not in raw:
    fail('pasting until memory runs out: exit %d\n%s' % (status, err[:2000]))

# 6. a save that the card has no room for leaves the old file as it was, and the text held as unsaved
status, saved, screen, raw, err = run('x<F2><ESC><ESC>', KILO_DISK=500)
if status != 0 or b'Card is full' not in raw or b'Unsaved' not in raw or saved != sample_text or beside() is not None:
    fail('a full card: exit %d\n%s' % (status, err[:2000]))

# 7. a save leaves nothing beside the file, and one that cannot be renamed says where the text is
status, saved, _, _, err = run('x<F2><ESC><ESC>')
if status != 0 or saved != b'x' + sample_text or beside() is not None:
    fail('a save: exit %d\n%s' % (status, err[:2000]))
status, saved, _, raw, err = run('x<F2><ESC><ESC>', KILO_NORENAME=1)
if status != 0 or b"Can't rename" not in raw or beside() != b'x' + sample_text:
    fail('a save that cannot be renamed: exit %d\n%s' % (status, err[:2000]))
print('memory and card limits: checked')

# 8. every allocation in every case fails in turn, alone
swept = 0
for n in names:
    status, _, _, _, err = run(scripts[n], **how[n])
    for at in range(1, allocations(err) + 1):
        status, _, _, _, err = run(scripts[n], KILO_FAIL_AT=at, **how[n])
        swept += 1
        if status not in (0, 2):
            fail('%s with allocation %d failing: exit %d\n%s' % (n, at, status, err[:2000]))
            break
print('single failures: %d runs' % swept)

# 9. random keys in a heap of random size
plain = list('abcxyz  ()=.,019') + ['-', '-', '[', '[', ']', ']', '"', "'", '\\', 'local ', 'end', '--[[', ']]', '--']
moves = ['<UP>', '<DOWN>', '<LEFT>', '<RIGHT>', '<HOME>', '<END>', '<PGUP>', '<PGDN>', '<S-LEFT>', '<S-RIGHT>']
edits = ['<ENTER>', '<BS>', '<DEL>', '<TAB>', '<C-TAB>']
marks = ['<F4>', '<C-c>', '<C-x>', '<C-v>', '<ESC>']
finds = ['l', 'o', 'c', 'a', ' ', 'e', 'n', 'd', '<BS>', '<DOWN>', '<UP>', '1']

def random_keys(rng, n):
    out = []
    for _ in range(n):
        r = rng.random()
        if r < 0.30:
            out.append(rng.choice(plain))
        elif r < 0.62:
            out.append(rng.choice(moves) if rng.random() < 0.7 else '<%s*%d>' % (rng.choice(['UP', 'DOWN', 'LEFT', 'RIGHT']), rng.randint(2, 40)))
        elif r < 0.80:
            out.append(rng.choice(edits))
        elif r < 0.94:
            out.append(rng.choice(marks))
        elif r < 0.97:
            out.append('<F3>' + ''.join(rng.choice(finds) for _ in range(rng.randint(1, 6))) + rng.choice(['<ENTER>', '<ESC>']))
        elif r < 0.985:
            out.append('<C-l>')
        else:
            out.append('<F2>')
    return ''.join(out) + '<ESC><F2><ESC><ESC>x'

runs = int(os.environ.get('RANDOM_RUNS', 300))
seed0 = int(os.environ.get('SEED', 1))
for seed in range(seed0, seed0 + runs):
    rng = random.Random(seed)
    keys = random_keys(rng, rng.randint(20, 400))
    start = rng.random() < 0.85
    env = {}
    if rng.random() < 0.7:
        env['KILO_HEAP'] = rng.randint(300, loaded + 6000)
    status, _, _, _, err = run(keys, start=start, **env)
    if status not in (0, 2):
        fail('random keys, SEED=%d RANDOM_RUNS=1 %s: exit %d\n%s' % (seed, env, status, err[:2000]))
        break
print('random keys: %d runs' % runs)

if failures:
    sys.exit('%d checks failed' % len(failures))
print('all checks passed')
