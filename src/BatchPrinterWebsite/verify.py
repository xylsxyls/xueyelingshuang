#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Verify generated navigation, SEO metadata and actual installer integrity."""
import argparse
import hashlib
from html.parser import HTMLParser
import json
from pathlib import Path
from urllib.parse import unquote, urlparse
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parent
OUT = ROOT / 'cache' / 'dist'


class Document(HTMLParser):
    def __init__(self):
        super().__init__(convert_charrefs=True)
        self.links = []
        self.ids = set()
        self.h1 = 0
        self.meta = {}
        self.canonical = ''
        self.alternates = {}
        self.schema = []
        self.in_schema = False

    def handle_starttag(self, tag, attrs):
        attrs = dict(attrs)
        if attrs.get('id'):
            assert attrs['id'] not in self.ids, 'Duplicate ID: ' + attrs['id']
            self.ids.add(attrs['id'])
        if tag == 'h1':
            self.h1 += 1
        if tag == 'meta':
            self.meta[attrs.get('name', attrs.get('property', ''))] = attrs.get('content', '')
        if tag == 'link' and attrs.get('rel') == 'canonical':
            self.canonical = attrs.get('href')
        if tag == 'link' and attrs.get('rel') == 'alternate':
            self.alternates[attrs.get('hreflang')] = attrs.get('href')
        if tag == 'script' and attrs.get('type') == 'application/ld+json':
            self.in_schema = True
        for attr in ('href', 'src'):
            if attrs.get(attr):
                self.links.append(attrs[attr])

    def handle_data(self, value):
        if self.in_schema:
            self.schema.append(json.loads(value))

    def handle_endtag(self, tag):
        if tag == 'script':
            self.in_schema = False


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--site-url', help='Public HTTPS origin passed to build.py')
    args = parser.parse_args()
    config = json.loads((ROOT / 'site.json').read_text(encoding='utf-8'))
    origin = (args.site_url or config.get('site_url', '')).rstrip('/')
    docs = {}
    for path in OUT.rglob('*.html'):
        parser = Document()
        parser.feed(path.read_text(encoding='utf-8'))
        docs[path.resolve()] = parser
    assert len(docs) == 9 and (OUT / '404.html').resolve() in docs, 'Expected eight pages and a 404 page'
    count = 0
    for path, doc in docs.items():
        if path.name == '404.html':
            continue
        assert doc.h1 == 1, '{} must contain one h1'.format(path)
        assert doc.meta.get('description'), 'Missing page description: ' + str(path)
        assert doc.meta.get('robots', '').startswith('index,follow'), 'Page blocks indexing'
        assert doc.schema, 'Missing structured data'
        if origin:
            assert doc.canonical.startswith(origin + '/'), 'Invalid canonical'
            assert all(key in doc.alternates for key in ('zh-CN', 'en', 'x-default'))
        for value in doc.links:
            parsed = urlparse(value)
            if parsed.scheme or parsed.netloc:
                continue
            target = (OUT / unquote(parsed.path).lstrip('/')) if parsed.path.startswith('/') else (path.parent / unquote(parsed.path) if parsed.path else path)
            if target.is_dir():
                target /= 'index.html'
            target = target.resolve()
            assert target.exists(), 'Broken link {} in {}'.format(value, path)
            if parsed.fragment and target in docs:
                assert unquote(parsed.fragment) in docs[target].ids, 'Broken anchor {} in {}'.format(value, path)
            count += 1
    manifest = json.loads((OUT / 'releases.json').read_text(encoding='utf-8'))
    assert manifest['version'] == config['version'] and manifest['date'] == config['release_date'], 'Release identity mismatch'
    installers = 0
    for key, platform in manifest['platforms'].items():
        declared = {i['file']: i for i in config['downloads'][key]}
        assert set(declared) == {i['file'] for i in platform}, 'Download list differs from site.json'
        for item in platform:
            assert declared[item['file']]['sha256'] == item['sha256'], 'Published digest differs from site.json'
            if item.get('url'):
                continue
            path = OUT / 'releases' / item['file']
            assert path.stat().st_size == item['size_bytes'], 'Installer size mismatch'
            assert hashlib.sha256(path.read_bytes()).hexdigest() == item['sha256'], 'Installer checksum mismatch'
            installers += 1
    expected = {item['file'] for items in manifest['platforms'].values() for item in items if not item.get('url')}
    assert {item.name for item in (OUT / 'releases').glob('*') if item.is_file()} == expected, 'Unexpected release file'
    if origin:
        tree = ET.parse(str(OUT / 'sitemap.xml'))
        urls = tree.findall('{http://www.sitemaps.org/schemas/sitemap/0.9}url')
        assert len(urls) == 8, 'Expected 8 sitemap entries'
        assert 'Sitemap: ' + origin + '/sitemap.xml' in (OUT / 'robots.txt').read_text()
    print('PASS: {} pages, {} local links/assets, {} installer checksum(s), metadata and sitemap.'.format(len(docs) - 1, count, installers))


if __name__ == '__main__':
    main()
