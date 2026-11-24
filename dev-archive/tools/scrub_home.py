"""Replace home-folder paths (drive:/Users/<name>) with ~ in kept logs, so they can go to GitHub."""
import re, sys
PAT = re.compile(r"[A-Za-z]:[\/]+Users[\/]+[^\/\s]+")
for f in sys.argv[1:]:
    s = open(f, encoding="utf-8", errors="replace").read()
    t = PAT.sub("~", s)
    if t != s:
        open(f, "w", encoding="utf-8").write(t)
        print("scrubbed", f)
