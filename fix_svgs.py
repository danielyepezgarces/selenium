import os

for fname in ['selenium_v1.svg', 'selenium_v2.svg', 'selenium_v3.svg']:
    p = os.path.join(r"C:\thorium", fname)
    if os.path.exists(p):
        with open(p, 'r', encoding='utf-8') as f:
            s = f.read()
        if 'viewBox' not in s:
            s = s.replace('width="1254" height="1254">', 'viewBox="0 0 1254 1254" width="100%" height="100%">')
            with open(p, 'w', encoding='utf-8') as f:
                f.write(s)
        print(f"Updated viewBox in {fname}")
