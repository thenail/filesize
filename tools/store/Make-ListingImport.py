"""Fills a Partner Center listing export with File Size's 19 listings.

    python tools/store/Make-ListingImport.py <exported.csv>

Partner Center: app overview > Store listings > Export listing gives the
.csv; this fills in its language columns from packaging/store/listings.json
and makes build/store/listing-import/FileSize, a folder with the .csv and
each language's screenshots (tools/screenshots/Out/<language>, or the
English ones in packaging/store/Screenshots where a language has none yet).
Import that folder with Import listings > Import folder.

Rows other than ours are left as they came, so the IDs and anything not
ours stay Partner Center's.
"""
import csv, json, os, shutil, sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
FOLDER = 'FileSize'
SHOTS = ['drive.png', 'list.png', 'duplicates.png']


def main(exported):
    listings = json.load(open(os.path.join(ROOT, 'packaging', 'store', 'listings.json'), encoding='utf-8'))
    with open(exported, encoding='utf-8-sig', newline='') as f:
        rows = list(csv.reader(f))
    header = rows[0]
    languages = header[4:]
    missing = [l for l in languages if l and l not in listings]
    if missing:
        sys.exit('no listing for: ' + ', '.join(missing))

    out = os.path.join(ROOT, 'build', 'store', 'listing-import', FOLDER)
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)

    # The screenshot folders are named as the app names its languages (pt-BR).
    made = os.path.join(ROOT, 'tools', 'screenshots', 'Out')
    by_lower = {d.lower(): d for d in os.listdir(made)} if os.path.isdir(made) else {}
    english = os.path.join(ROOT, 'packaging', 'store', 'Screenshots')
    sources = {}
    for lang in languages:
        own = by_lower.get(lang)
        folder = os.path.join(made, own) if own else None
        if folder and all(os.path.exists(os.path.join(folder, s)) for s in SHOTS):
            sources[lang] = (folder, True)
        else:
            sources[lang] = (english, False)

    values = {}
    for lang in languages:
        l = listings[lang]
        v = {
            'Title': 'File Size',
            'Description': '\n\n'.join(l['description']),
            'ShortDescription': l['short'],
            'ReleaseNotes': '',
        }
        for i, feature in enumerate(l['features'], 1):
            v[f'Feature{i}'] = feature
        for i, term in enumerate(l['keywords'], 1):
            v[f'SearchTerm{i}'] = term
        folder, own = sources[lang]
        for i, (shot, caption) in enumerate(zip(SHOTS, l['captions']), 1):
            target = os.path.join(out, lang if own else 'en-us', shot)
            if not os.path.exists(target):
                os.makedirs(os.path.dirname(target), exist_ok=True)
                shutil.copyfile(os.path.join(folder, shot), target)
            v[f'DesktopScreenshot{i}'] = f'{FOLDER}/{lang if own else "en-us"}/{shot}'
            v[f'DesktopScreenshotCaption{i}'] = caption
        values[lang] = v

    for row in rows[1:]:
        for col, lang in enumerate(languages, 4):
            if row and row[0] in values[lang]:
                while len(row) <= col:
                    row.append('')
                row[col] = values[lang][row[0]]

    target = os.path.join(out, 'listings.csv')
    with open(target, 'w', encoding='utf-8-sig', newline='') as f:
        csv.writer(f, lineterminator='\r\n').writerows(rows)

    own = sorted(l for l in languages if sources[l][1])
    print(f'{target}\n{len(languages)} languages; own screenshots: {", ".join(own) or "none"}; '
          f'the rest use English ones')


if __name__ == '__main__':
    main(sys.argv[1])
