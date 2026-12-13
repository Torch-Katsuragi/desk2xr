"""Manage Desk2XR on Google Play via Android Publisher API v3.

Usage:
    python scripts/play.py status
    python scripts/play.py upload dist/Desk2XR-AndroidXR-v0.2.0.aab --track internal --name "0.2.0" [--apply] [--hold]
    python scripts/play.py listing --lang ja-JP --title "Desk2XR" --short "..." --full listing.txt [--apply]
    python scripts/play.py images icon --lang ja-JP --add icon-512.png [--replace] [--apply]

By default runs in dry-run mode (deletes the edit before commit). Pass --apply to commit.
"""

import argparse
import os
import sys
from pathlib import Path

from google.oauth2 import service_account
from googleapiclient.discovery import build
from googleapiclient.errors import HttpError
from googleapiclient.http import MediaFileUpload

DEFAULT_KEY = Path.home() / '.gcp-keys' / 'nemurigi-play-console.json'
PACKAGE = 'com.k_root.desk2xr'
SCOPES = ['https://www.googleapis.com/auth/androidpublisher']
IMAGE_TYPES = (
    'phoneScreenshots', 'sevenInchScreenshots', 'tenInchScreenshots',
    'icon', 'featureGraphic', 'tvBanner', 'tvScreenshots', 'wearScreenshots',
)


class PlayClient:
    def __init__(self, key_path: Path):
        if not key_path.exists():
            raise FileNotFoundError(f'Service account key not found: {key_path}')
        creds = service_account.Credentials.from_service_account_file(str(key_path), scopes=SCOPES)
        self.api = build('androidpublisher', 'v3', credentials=creds, cache_discovery=False)
        self.edits = self.api.edits()
        self.edit_id = self.edits.insert(packageName=PACKAGE, body={}).execute()['id']

    def _kw(self, **extra):
        return dict(packageName=PACKAGE, editId=self.edit_id, **extra)

    def finish(self, apply: bool, hold: bool = False):
        if apply:
            self.edits.commit(**self._kw(changesNotSentForReview=hold)).execute()
            print('Committed.' + (' (saved without sending for review)' if hold else ' (sent for review)'))
        else:
            self.edits.delete(**self._kw()).execute()
            print('Dry-run complete (edit discarded; pass --apply to commit).')

    def status(self):
        tracks = self.edits.tracks().list(**self._kw()).execute().get('tracks', [])
        for t in tracks:
            for r in t.get('releases', []):
                print('track %-9s %-12s %-10s versionCodes=%s' % (
                    t['track'], r.get('name'), r.get('status'), r.get('versionCodes')))
        bundles = self.edits.bundles().list(**self._kw()).execute().get('bundles', [])
        print('bundles:', [b['versionCode'] for b in bundles])
        for l in self.edits.listings().list(**self._kw()).execute().get('listings', []):
            print('listing %-6s title=%r short=%r' % (l['language'], l.get('title'), l.get('shortDescription')))
            for it in ('phoneScreenshots', 'sevenInchScreenshots', 'tenInchScreenshots'):
                n = len(self.edits.images().list(**self._kw(language=l['language'], imageType=it))
                        .execute().get('images', []))
                print('        %-22s %d image(s)' % (it, n))

    def upload(self, aab: str, track: str, notes: dict, apply: bool, hold: bool):
        media = MediaFileUpload(aab, mimetype='application/octet-stream', resumable=True,
                                chunksize=8 * 1024 * 1024)
        req = self.edits.bundles().upload(**self._kw(media_body=media))
        resp = None
        while resp is None:
            st, resp = req.next_chunk()
            if st:
                print('  upload %3d%%' % int(st.progress() * 100), end='\r')
        vc = resp['versionCode']
        print('\nbundle versionCode=%s sha256=%s' % (vc, resp.get('sha256', '')[:12]))

        cur = self.edits.tracks().get(**self._kw(track=track)).execute()
        prev = (cur.get('releases') or [{}])[0]
        release = {
            'name': notes.get('name') or str(vc),
            'versionCodes': [str(vc)],
            'status': 'completed',
        }
        if prev.get('countryTargeting'):
            release['countryTargeting'] = prev['countryTargeting']
        rn = [{'language': lang, 'text': text} for lang, text in notes.get('text', {}).items()]
        if rn:
            release['releaseNotes'] = rn
        self.edits.tracks().update(**self._kw(track=track, body={'track': track, 'releases': [release]})).execute()
        print('track %s <- release %r (%s)' % (track, release['name'], ', '.join(x['language'] for x in rn) or 'no notes'))
        self.finish(apply, hold)

    def promote(self, version_code: int, track: str, notes: dict, apply: bool, hold: bool):
        cur = self.edits.tracks().get(**self._kw(track=track)).execute()
        prev = (cur.get('releases') or [{}])[0]
        release = {
            'name': notes.get('name') or str(version_code),
            'versionCodes': [str(version_code)],
            'status': 'completed',
        }
        if prev.get('countryTargeting'):
            release['countryTargeting'] = prev['countryTargeting']
        rn = [{'language': lang, 'text': text} for lang, text in notes.get('text', {}).items()]
        if rn:
            release['releaseNotes'] = rn
        self.edits.tracks().update(**self._kw(track=track, body={'track': track, 'releases': [release]})).execute()
        print('track %s <- versionCode=%s release %r (%s)' % (
            track, version_code, release['name'], ', '.join(x['language'] for x in rn) or 'no notes'))
        self.finish(apply, hold)

    def listing(self, lang: str, title: str | None, short: str | None, full: str | None, apply: bool):
        cur = {l['language']: l for l in self.edits.listings().list(**self._kw()).execute().get('listings', [])}
        body = dict(cur.get(lang, {'language': lang}))
        changed = False
        for key, val in (('title', title), ('shortDescription', short), ('fullDescription', full)):
            if val is not None and body.get(key) != val:
                body[key] = val
                changed = True
        if not changed:
            print('No listing changes for', lang)
            self.edits.delete(**self._kw()).execute()
            return
        self.edits.listings().update(**self._kw(language=lang, body=body)).execute()
        self.finish(apply)

    def images(self, image_type: str, lang: str, add: list[str], replace: bool, apply: bool):
        cur = self.edits.images().list(**self._kw(language=lang, imageType=image_type)).execute().get('images', [])
        print('%s/%s: currently %d image(s)' % (lang, image_type, len(cur)))
        if replace and cur:
            self.edits.images().deleteall(**self._kw(language=lang, imageType=image_type)).execute()
        for f in add:
            mime = 'image/png' if f.lower().endswith('.png') else 'image/jpeg'
            r = self.edits.images().upload(**self._kw(language=lang, imageType=image_type,
                                                       media_body=MediaFileUpload(f, mimetype=mime))).execute()
            print('  + %s -> id=%s' % (f, r['image']['id']))
        self.finish(apply)


def main(argv):
    if hasattr(sys.stdout, 'reconfigure'):
        sys.stdout.reconfigure(encoding='utf-8')
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--key', default=os.environ.get('PLAY_SERVICE_ACCOUNT_JSON', str(DEFAULT_KEY)))
    sub = p.add_subparsers(dest='cmd', required=True)
    sub.add_parser('status')

    u = sub.add_parser('upload')
    u.add_argument('aab')
    u.add_argument('--track', default='internal', help='internal / alpha / beta / production')
    u.add_argument('--name', help='Release name (default: versionCode)')
    u.add_argument('--notes-ja', help='Japanese release notes file')
    u.add_argument('--notes-en', help='English release notes file')
    u.add_argument('--apply', action='store_true')
    u.add_argument('--hold', action='store_true')

    pr = sub.add_parser('promote')
    pr.add_argument('version_code', type=int)
    pr.add_argument('--track', default='alpha', help='internal / alpha / beta / production')
    pr.add_argument('--name', help='Release name (default: versionCode)')
    pr.add_argument('--notes-ja', help='Japanese release notes file')
    pr.add_argument('--notes-en', help='English release notes file')
    pr.add_argument('--apply', action='store_true')
    pr.add_argument('--hold', action='store_true')

    l = sub.add_parser('listing')
    l.add_argument('--lang', default='ja-JP')
    l.add_argument('--title')
    l.add_argument('--short')
    l.add_argument('--full', help='Full description text file')
    l.add_argument('--apply', action='store_true')

    i = sub.add_parser('images')
    i.add_argument('type', choices=IMAGE_TYPES)
    i.add_argument('--lang', default='ja-JP')
    i.add_argument('--add', nargs='*', default=[])
    i.add_argument('--replace', action='store_true')
    i.add_argument('--apply', action='store_true')

    a = p.parse_args(argv)
    play = PlayClient(Path(a.key))
    try:
        if a.cmd == 'status':
            play.status()
            play.edits.delete(**play._kw()).execute()
        elif a.cmd == 'upload':
            notes = {'name': a.name, 'text': {}}
            if a.notes_ja:
                notes['text']['ja-JP'] = Path(a.notes_ja).read_text(encoding='utf-8').strip()[:500]
            if a.notes_en:
                notes['text']['en-US'] = Path(a.notes_en).read_text(encoding='utf-8').strip()[:500]
            play.upload(a.aab, a.track, notes, a.apply, a.hold)
        elif a.cmd == 'promote':
            notes = {'name': a.name, 'text': {}}
            if a.notes_ja:
                notes['text']['ja-JP'] = Path(a.notes_ja).read_text(encoding='utf-8').strip()[:500]
            if a.notes_en:
                notes['text']['en-US'] = Path(a.notes_en).read_text(encoding='utf-8').strip()[:500]
            play.promote(a.version_code, a.track, notes, a.apply, a.hold)
        elif a.cmd == 'listing':
            full = Path(a.full).read_text(encoding='utf-8').strip() if a.full else None
            play.listing(a.lang, a.title, a.short, full, a.apply)
        elif a.cmd == 'images':
            play.images(a.type, a.lang, a.add, a.replace, a.apply)
    except HttpError as e:
        print('API error %s: %s' % (e.status_code, e.reason), file=sys.stderr)
        try:
            play.edits.delete(**play._kw()).execute()
        except HttpError:
            pass
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
