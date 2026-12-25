#!/usr/bin/env python3
# test-hvweb-select.py OUT -- the text view in a real browser (plan-hvweb W8):
# the text messages test-hvweb-view.py saved in OUT (text-K.bin) given to
# view.js's HV.TextView in headless Chrome, as the page gives them; the row
# that says OUT/text-row.txt's line selected as a person would (a range over
# it) and the selection read back, as Ctrl+C would copy it. Chrome: $CHROME,
# else Playwright's headless shell under ~/.cache/ms-playwright.
# Prints ok and FAIL lines; exit 1 on a failure, 2 when there is no Chrome.
import base64, glob, html, os, re, subprocess, sys

out = sys.argv[1]
here = os.path.dirname(os.path.abspath(__file__))
viewjs = os.path.join(here, "..", "c4ix", "user", "hvweb", "view.js")
chrome = os.environ.get("CHROME") or next(iter(sorted(glob.glob(os.path.expanduser(
    "~/.cache/ms-playwright/chromium_headless_shell-*/chrome-headless-shell-linux64/chrome-headless-shell")), reverse=True)), None)
if not chrome or not os.access(chrome, os.X_OK):
    print("test-hvweb-select: no headless Chrome ($CHROME, or Playwright's under ~/.cache/ms-playwright)")
    sys.exit(2)
want = open(os.path.join(out, "text-row.txt")).read().strip()
n = int(open(os.path.join(out, "text-sums.txt")).read().split()[0])
msgs = [base64.b64encode(open(os.path.join(out, "text-%d.bin" % k), "rb").read()).decode()
        for k in range(n) if os.path.exists(os.path.join(out, "text-%d.bin" % k))]
page = os.path.join(out, "select.html")
open(page, "w").write("""<!DOCTYPE html><html><head><meta charset="utf-8"></head><body>
<div id="t" class="text"></div><pre id="out">not run</pre>
<script src="file://%s"></script>
<script>
var tv = HV.TextView(document.getElementById('t')), bad = 0;
%s.forEach(function (b) { if (tv.apply(Uint8Array.from(atob(b), function (c) { return c.charCodeAt(0); })) !== 1) bad++; });
var row = -1, want = %s;
for (var r = 0; r < tv.rows; r++) if (tv.text(r).replace(/\\s+$/, '') === want) row = r;
var res = 'bad ' + bad + ' rows ' + tv.rows + ' cursors ' + document.querySelectorAll('#t .cur').length;
if (row < 0) res += ' norow';
else {
  var rng = document.createRange(); rng.selectNodeContents(tv.rowEls[row]);
  var s = window.getSelection(); s.removeAllRanges(); s.addRange(rng);
  res += ' row ' + row + ' sel [' + s.toString().replace(/\\s+$/, '') + ']';
}
document.getElementById('out').textContent = res;
</script></body></html>""" % (os.path.abspath(viewjs), repr(msgs).replace("'", '"'), repr(want).replace("'", '"')))
p = subprocess.run([chrome, "--no-sandbox", "--disable-gpu", "--allow-file-access-from-files", "--dump-dom", "file://" + os.path.abspath(page)],
                   stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, timeout=120, stdin=subprocess.DEVNULL)
dom = p.stdout.decode("utf-8", "replace")
m = re.search(r'<pre id="out">(.*?)</pre>', dom, re.S)
res = html.unescape(m.group(1)) if m else "(no page: chrome %d)" % p.returncode
fail = 0
def check(c, msg):
    global fail
    print(("  ok    " if c else "  FAIL  ") + msg, flush=True)
    if not c: fail = 1
print("test-hvweb-select: %d text messages in %s" % (len(msgs), os.path.basename(chrome)))
check(res.startswith("bad 0 rows 25"), "headless Chrome: view.js took every text message, 25 rows (%s)" % res)
check(" cursors 1" in res, "... the cursor marked in one cell")
check("sel [%s]" % want in res, "... the row selected reads %r, as a copy would give it" % want)
sys.exit(fail)
