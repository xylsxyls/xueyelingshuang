# -*- coding: utf-8 -*-
"""Check generated HTML, local links, SEO metadata and installer integrity."""
import argparse
import hashlib
import json
from html.parser import HTMLParser
from pathlib import Path
from urllib.parse import urlsplit, unquote
from xml.etree import ElementTree

ROOT = Path(__file__).resolve().parent
OUT = ROOT / 'cache' / 'site' / 'dist'


def require(condition, message):
    if not condition:
        raise ValueError(message)


class Page(HTMLParser):
    def __init__(self, path):
        HTMLParser.__init__(self, convert_charrefs=True)
        self.path = path
        self.links, self.ids, self.schemas = [], set(), []
        self.h1 = 0
        self.has_title = self.has_description = self.has_lang = False
        self.canonical = ''
        self.alternates = set()
        self.current_script = None
        self.script_text = ''
        self.feed(path.read_text(encoding='utf-8'))
        self.close()

    def handle_starttag(self, tag, attrs):
        attrs = dict(attrs)
        if 'id' in attrs:
            require(attrs['id'] not in self.ids, ('Duplicate ID', self.path, attrs['id']))
            self.ids.add(attrs['id'])
        if tag == 'h1':
            self.h1 += 1
        if tag == 'title':
            self.has_title = True
        if tag == 'html':
            self.has_lang = bool(attrs.get('lang'))
        if tag == 'meta' and attrs.get('name') == 'description':
            self.has_description = bool(attrs.get('content'))
        if tag == 'link' and attrs.get('rel') == 'canonical':
            self.canonical = attrs.get('href', '')
        if tag == 'link' and attrs.get('rel') == 'alternate':
            self.alternates.add(attrs.get('hreflang'))
        if tag == 'script' and attrs.get('type') in ('application/json', 'application/ld+json'):
            self.current_script = attrs['type']
            self.script_text = ''
        for attribute in ('href', 'src'):
            if attribute in attrs:
                self.links.append(attrs[attribute])
        if tag == 'img':
            require('alt' in attrs, ('Missing alt text', self.path, attrs))

    def handle_data(self, data):
        if self.current_script:
            self.script_text += data

    def handle_endtag(self, tag):
        if tag == 'script' and self.current_script:
            value = json.loads(self.script_text)
            if self.current_script == 'application/ld+json':
                self.schemas.append(value)
            self.current_script = None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--site-url', help='Use the same origin override as build.py')
    args = parser.parse_args()
    paths = list(OUT.rglob('*.html'))
    require(len(paths) == 9, 'Expected 8 bilingual pages and a 404 page')
    pages = {p.resolve(): Page(p) for p in paths}
    config = json.loads((ROOT / 'site.json').read_text(encoding='utf-8'))
    origin = (config['site_url'] if args.site_url is None else args.site_url).rstrip('/')
    checked = 0
    for path, page in pages.items():
        require(page.h1 == 1, ('Expected exactly one H1', path))
        require(page.has_title and page.has_description and page.has_lang, ('Missing metadata', path))
        require(len(page.schemas) == 1, ('Missing structured data', path))
        if origin and path.name != '404.html':
            expected = origin + '/' + path.relative_to(OUT).as_posix().replace('index.html', '')
            require(page.canonical == expected, ('Wrong canonical URL', path))
            require(page.alternates == {'zh-CN', 'en', 'x-default'}, ('Missing language alternatives', path))
        for url in page.links:
            parsed = urlsplit(url)
            if parsed.scheme or parsed.netloc:
                continue
            base = OUT if parsed.path.startswith('/') else path.parent
            target = (base / unquote(parsed.path).lstrip('/')).resolve() if parsed.path else path
            if target.is_dir():
                target = target / 'index.html'
            require(OUT in target.parents and target.is_file(), ('Broken local link', path, url, str(target)))
            if parsed.fragment and target.suffix == '.html':
                require(target in pages and parsed.fragment in pages[target].ids, ('Broken anchor', path, url))
            checked += 1
    metadata = json.loads((OUT / 'downloads.json').read_text(encoding='utf-8'))
    for platform, items in metadata.items():
        for item in items:
            if item['url']:
                continue
            file = OUT / 'packages' / item['file']
            require(file.stat().st_size == item['size_bytes'], ('Wrong file size', file))
            digest = hashlib.sha256()
            with file.open('rb') as stream:
                for chunk in iter(lambda: stream.read(1048576), b''):
                    digest.update(chunk)
            require(digest.hexdigest() == item['sha256'], ('Wrong checksum', file))
    robots = (OUT / 'robots.txt').read_text(encoding='utf-8')
    require('Allow: /' in robots and 'Disallow: /\n' not in robots, 'Unexpected robots.txt rules')
    if origin:
        tree = ElementTree.parse(str(OUT / 'sitemap.xml'))
        entries = tree.findall('{http://www.sitemaps.org/schemas/sitemap/0.9}url')
        expected_urls = {p.canonical for path, p in pages.items() if path.name != '404.html'}
        actual_urls = {entry.findtext('{http://www.sitemaps.org/schemas/sitemap/0.9}loc') for entry in entries}
        require(len(entries) == 8 and actual_urls == expected_urls, 'Unexpected sitemap URLs')
        require(origin + '/sitemap.xml' in robots, 'Missing sitemap in robots.txt')
    print('PASS: {} pages, {} local links/anchors, language alternatives, structured data, sitemap and package checksums.'.format(len(paths), checked))


if __name__ == '__main__':
    main()
