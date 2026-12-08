#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Build the complete static website with Python 3.6+ and no dependencies."""
import argparse
import hashlib
import html
import json
import os
import re
from pathlib import Path
import shutil
from urllib.parse import urlparse

ROOT = Path(__file__).resolve().parent
OUT = ROOT / 'cache' / 'dist'
CONFIG = json.loads((ROOT / 'site.json').read_text(encoding='utf-8'))

ICONS = {
    'printer': '<path d="M6 9V3h12v6M6 18H3V9h18v9h-3"/><path d="M6 14h12v8H6zM8 18h8M17 11h1"/>',
    'windows': '<path fill="currentColor" stroke="none" d="M2 4.2l8-1.1v8H2zm9.5-1.3L22 1.5v9.6H11.5zM2 12.7h8v8l-8-1.1zm9.5 0H22v9.8l-10.5-1.5z"/>',
    'apple': '<path fill="currentColor" stroke="none" d="M16.5 1c.2 2-1 4-3.1 4.3-.3-1.9 1.1-3.9 3.1-4.3zM20.5 17.4c-.6 1.4-.9 2-1.7 3.2-1.1 1.6-2.6 3.6-4.5 3.6-1.6 0-2-.9-4.2-.9-2.1 0-2.6.9-4.2.9-1.8 0-3.2-1.8-4.3-3.4C-1.5 16.3-.8 9.4 3 7.4c1.3-.7 3-.7 4.5-.1 1.2.5 2 .6 2.5.6.6 0 1.4-.2 2.8-.7 1.5-.6 3.5-.5 4.9.3.8.5 1.4 1.1 1.9 1.8-3.9 2.3-3.3 6.8.9 8.1z" transform="translate(2 0) scale(.88)"/>',
    'linux': '<path d="M8 9V6a4 4 0 0 1 8 0v3l3 7-2 4H7l-2-4 3-7Z"/><path d="M8 21H3l3-5m10 5h5l-3-5M10 8h.01M14 8h.01m-4 3 2 1 2-1"/><ellipse cx="12" cy="16" rx="3" ry="4"/>',
    'arrow': '<path d="M4 12h16m-6-6 6 6-6 6"/>',
    'download': '<path d="M12 3v12m-5-5 5 5 5-5M4 16v5h16v-5"/>',
    'folder': '<path d="M3 7V4h7l2 3h9v14H3V7Zm0 3h18"/>',
    'sliders': '<path d="M6 3v5m0 4v9m6-18v11m0 4v3m6-18v2m0 4v12M3 8h6m0 6h6m0-9h6"/>',
    'eye': '<path d="M2 12s3-7 10-7 10 7 10 7-3 7-10 7S2 12 2 12Z"/><circle cx="12" cy="12" r="3"/>',
    'check': '<path d="m5 12 4 4L19 6"/>',
    'file': '<path d="M5 2h9l5 5v15H5V2Zm9 0v6h5M8 12h8m-8 4h8"/>',
    'shield': '<path d="m12 2 9 4v6c0 5-9 10-9 10S3 17 3 12V6l9-4Z"/><path d="m8 12 3 3 5-6"/>',
    'globe': '<circle cx="12" cy="12" r="10"/><ellipse cx="12" cy="12" rx="4" ry="10"/><path d="M2 12h20"/>',
    'chevron': '<path d="m8 10 4 4 4-4"/>',
    'menu': '<path d="M4 6h16M4 12h16M4 18h16"/>',
    'copy': '<rect x="8" y="8" width="13" height="13" rx="2"/><path d="M16 8V3H3v13h5"/>',
    'clock': '<circle cx="12" cy="12" r="9"/><path d="M12 6v6l4 2"/>',
}


def esc(value):
    return html.escape(str(value), quote=True)


def icon(name, cls=''):
    return '<svg class="icon {}" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.7" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">{}</svg>'.format(cls, ICONS[name])


def text(en, zh, english):
    return en if english else zh


def link(page, target):
    return Path(os.path.relpath(target, str(Path(page).parent))).as_posix()


def route(page):
    return '/' if page == 'index.html' else '/' + page.replace('index.html', '')


def brand_document(document):
    """Rename visible branding while preserving existing installer paths and URLs."""
    name = CONFIG.get('name', 'BatchPrinter')
    zh_name = CONFIG.get('name_zh', '批量打印助手')
    pattern = r'(?<![A-Za-z0-9_/\\-])BatchPrinter(?![A-Za-z0-9_.-])'
    # JSON-LD is data, so use JSON escaping rather than HTML escaping there.
    def replace_schema(match):
        # Parse before substitution to safely handle quotes in future brand names.
        original = json.loads(match.group(1))
        def rename(value):
            if isinstance(value, dict):
                return {key: rename(item) for key, item in value.items()}
            if isinstance(value, list):
                return [rename(item) for item in value]
            if isinstance(value, str) and not value.startswith('https://'):
                return value.replace('BatchPrinter', name).replace('批量打印助手', zh_name)
            return value
        return '<script type="application/ld+json">' + json.dumps(rename(original), ensure_ascii=False).replace('<', '\\u003c') + '</script>'
    schema_pattern = r'<script type="application/ld\+json">(.*?)</script>'
    schema_match = re.search(schema_pattern, document, flags=re.S)
    schema_output = replace_schema(schema_match) if schema_match else ''
    document = re.sub(schema_pattern, '<!-- structured-data -->', document, flags=re.S)
    document = re.sub(pattern, lambda _: esc(name), document)
    document = document.replace('批量打印助手', esc(zh_name))
    return document.replace('<!-- structured-data -->', schema_output)


def releases():
    result = {}
    for platform, items in CONFIG['downloads'].items():
        result[platform] = []
        for item in items:
            item = dict(item)
            if item.get('url'):
                parsed = urlparse(item['url'])
                if parsed.scheme != 'https' or not parsed.netloc:
                    raise ValueError('Download URL must use HTTPS: ' + item['url'])
                if not item.get('sha256') or not item.get('size_bytes'):
                    raise ValueError('Remote downloads require sha256 and size_bytes')
            else:
                source = (ROOT / item['source']).resolve()
                if not source.is_file():
                    raise ValueError('Installer not found: ' + str(source))
                digest = hashlib.sha256(source.read_bytes()).hexdigest()
                if item.get('sha256') and item['sha256'] != digest:
                    raise ValueError('Installer SHA-256 does not match site.json: ' + source.name)
                if Path(item['file']).name != item['file']:
                    raise ValueError('Installer file must be a filename')
                dest = OUT / 'releases' / item['file']
                dest.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(str(source), str(dest))
                item.update(sha256=digest, size_bytes=source.stat().st_size)
            item.pop('source', None)
            result[platform].append(item)
    return result


def download_href(page, item):
    return item.get('url') or link(page, 'releases/' + item['file'])


def download_button(page, item, label, style='primary'):
    return '<a class="button {}" href="{}" download>{}{} {}</a>'.format(style, esc(download_href(page, item)), icon('download'), esc(label), icon('arrow', 'button-arrow'))


def platform_cards(page, english, data, detailed=False):
    cards = []
    for key, name, symbol, caption in [
        ('windows', 'Windows', 'windows', text('For your everyday workspace', '熟悉的工作环境，轻松开始', english)),
        ('macos', 'macOS', 'apple', text('macOS release availability', 'macOS 版本发布进度', english)),
        ('linux', 'Linux', 'linux', text('For your open workspace', '开放的系统，同样的高效', english)),
    ]:
        items = data.get(key, [])
        ready = bool(items)
        state = text('Available', '已发布', english) if ready else text('Coming later', '待发布', english)
        body = ''
        for item in items:
            body += download_button(page, item, text('Download ', '下载 ', english) + item['label'])
            body += '<p class="package-meta">v{} <span>·</span> {} MB <span>·</span> {}</p>'.format(esc(CONFIG['version']), round(item['size_bytes'] / 1024 / 1024, 1), esc(CONFIG['release_date']))
            if detailed:
                body += '<div class="checksum"><div>SHA-256 <button class="copy-button" type="button" data-copy="{}" aria-label="{}">{}</button></div><code>{}</code></div>'.format(esc(item['sha256']), text('Copy SHA-256', '复制 SHA-256', english), icon('copy'), esc(item['sha256']))
        if not ready:
            body = '<button type="button" class="button unavailable" disabled>{}{}</button><p class="package-meta">{}</p>'.format(icon('clock'), text('Installer coming later', '安装包准备中', english), text('No installer published yet', '安装包发布后将在这里提供下载', english))
        notes = ''
        if detailed:
            if key == 'windows':
                notes = text('64-bit Windows. Administrator permission is required. The current installer is unsigned. Printer settings depend on your installed driver.', '适用于 64 位 Windows，安装需要管理员权限。当前安装包尚未进行代码签名；打印选项以本机驱动支持为准。', english)
            else:
                notes = text('The website is ready for release packages. Platform compatibility and system requirements will be listed when a verified installer is available.', '此平台尚无可供下载的正式安装包。具体系统版本、芯片架构与安装方式将在安装包验证后公布。', english)
        cards.append('<article class="platform-card {}" id="{}"><div class="platform-top"><div class="os-symbol {}">{}</div><span class="status {}">{}</span></div><h3>{}</h3><p class="platform-caption">{}</p>{}{}</article>'.format('available' if ready else '', key, key, icon(symbol), 'ready' if ready else '', state, name, caption, body, '<p class="platform-note">' + notes + '</p>' if notes else ''))
    return '<div class="platform-grid">' + ''.join(cards) + '</div>'


def mockup(english):
    rows = [
        ('pdf', 'PDF', text('Project proposal.pdf', '项目方案.pdf', english), '12', '2'),
        ('word', 'W', text('Service agreement.docx', '服务合同.docx', english), '8', '1'),
        ('excel', 'X', text('Expense report.xlsx', '费用报表.xlsx', english), '3', '1'),
        ('image', 'IMG', text('Design reference.png', '设计参考图.png', english), '1', '1'),
    ]
    table = ''.join('<div class="app-row"><span class="fake-checkbox">✓</span><span class="file-type {}">{}</span><span class="file-name">{}</span><span class="row-pages">{}</span><span class="row-copies">{}</span><span class="row-status">{}</span></div>'.format(kind, badge, name, pages, copies, text('Ready', '待打印', english)) for kind, badge, name, pages, copies in rows)
    return '''<div class="product-stage" aria-label="{demo}">
      <div class="stage-orbit orbit-one"></div><div class="stage-orbit orbit-two"></div>
      <div class="format-float float-word">W<span>Word</span></div><div class="format-float float-pdf">PDF<span>{document}</span></div>
      <div class="app-window"><div class="app-titlebar"><span class="app-dot"></span><span class="app-dot"></span><span class="app-dot"></span><span class="app-window-title">BatchPrinter</span><span class="app-title-icon">− &nbsp; □ &nbsp; ×</span></div>
        <div class="app-layout"><aside class="app-sidebar"><div class="app-brand">{printer}<b>BatchPrinter</b></div><div class="app-side-item active">{folder}<span>{list_label}</span></div><div class="app-side-item">{sliders}<span>{settings}</span></div><div class="app-sidebar-bottom"><span class="online-dot"></span>{local}</div></aside>
        <div class="app-main"><div class="app-content-title"><b>{task}</b><span>4 {files}</span></div><div class="app-toolbar"><span class="app-add">＋ {add}</span><span>{folder} {import_label}</span></div><div class="app-table-head"><span class="fake-checkbox">✓</span><span>{name}</span><span>{pages}</span><span>{copies}</span><span>{state}</span></div>{table}<div class="app-printer-line">{printer}<span>{selected_printer}<b>Office Printer</b></span><span class="app-device-ready">● {device_ready}</span></div><div class="app-bottom"><span>{selected}</span><span class="app-start">{printer} {start}</span></div></div></div>
      </div><div class="preview-badge"><span class="preview-badge-icon">{check}</span><div><strong>{less}</strong><span>{all_types}</span></div></div><span class="demo-caption">{demo}</span>
    </div>'''.format(demo=text('Illustrative product interface', '产品界面示意', english), document=text('Document', '文档', english), printer=icon('printer'), folder=icon('folder'), sliders=icon('sliders'), list_label=text('My files', '文件清单', english), settings=text('Print settings', '打印设置', english), local=text('Local workspace', '本地工作空间', english), task=text('Print workspace', '批量打印工作台', english), files=text('files', '个文件', english), add=text('Add files', '添加文件', english), import_label=text('Scan folder', '扫描文件夹', english), name=text('File name', '文件名称', english), pages=text('Pages', '页数', english), copies=text('Copies', '份数', english), state=text('Status', '状态', english), table=table, selected_printer=text('Selected printer', '当前打印机', english), device_ready=text('Ready', '就绪', english), selected=text('4 files selected', '已选择 4 个文件', english), start=text('Start printing', '开始批量打印', english), check=icon('check'), less=text('Less clicking. More doing.', '少一点重复，多一点从容', english), all_types=text('Different files. One print list.', '不同格式，一个清单，统一打印', english))


def feature_cards(english):
    features = [
        ('folder', '01', text('Bring your files together', '文件不分散，批量导入更简单', english), text('Scan a folder, include subfolders, or drag in files from different locations. Keep your documents together in one print list.', '扫描文件夹和子文件夹，也可以从不同位置拖入文件。PDF、Word、Excel 和图片，集中到一个打印清单。', english), '<div class="mini-files"><span class="mini-file word">W</span><span class="mini-file pdf">PDF</span><span class="mini-file excel">X</span><span class="mini-file image">IMG</span></div>'),
        ('sliders', '02', text('Every file, your settings', '各有设置，也能统一安排', english), text('Set copies and orientation for individual files. Apply shared settings to selected items, and choose the printer for your batch.', '每份文件独立设置份数与横纵方向，选中文件也能统一应用设置。单面、双面、黑白或彩色，按需安排。', english), '<div class="mini-settings"><div><span>' + text('Copies', '打印份数', english) + '</span><b>− &nbsp; 2 &nbsp; ＋</b></div><div><span>' + text('Orientation', '纸张方向', english) + '</span><b class="selected-setting">' + text('Portrait', '纵向', english) + ' ✓</b></div></div>'),
        ('eye', '03', text('Preview before paper', '先看一眼，再放心打印', english), text('Open a preview to check pages and layout. Track each file’s submission status as the batch moves through the system print queue.', '打印前查看分页与排版，放大检查细节。提交过程中查看每份文件的状态，处理结果清楚可见。', english), '<div class="mini-preview"><div class="mini-paper"><i></i><i></i><i></i><i></i><i></i></div><div class="mini-preview-controls">− &nbsp; 100% &nbsp; ＋</div></div>'),
    ]
    return '<div class="feature-grid">' + ''.join('<article class="feature-card"><div class="feature-heading"><span class="feature-icon">{}</span><span>{}</span></div><h3>{}</h3><p>{}</p>{}</article>'.format(icon(kind), num, title, description, visual) for kind, num, title, description, visual in features) + '</div>'


def faq(english):
    pairs = [
        (text('Do I need an account to print?', '打印需要登录吗？', english), text('You can scan, preview and print locally while signed out or offline. Signing in through the shared desktop gateway provides your BatchPrinter account and VIP status.', '未登录或断网时也能在本机扫描、预览和打印。安装并连接共享桌面网关后，登录可查看账号和本产品的 VIP 状态。', english)),
        (text('Which document types can I add?', '可以添加哪些格式的文件？', english), text('You can add PDF, Word (.doc and .docx), Excel (.xls and .xlsx), and common images (.jpg, .jpeg, .png, .bmp, .gif, .tif and .tiff). Complex Office layouts, charts and headers may not be fully reproduced. Preview important documents before printing.', '可以添加 PDF、Word（.doc / .docx）、Excel（.xls / .xlsx），以及 JPG、JPEG、PNG、BMP、GIF、TIF、TIFF 图片。复杂 Office 排版、图表和页眉页脚可能无法完整还原，重要文件建议先预览确认。', english)),
        (text('Are all three platform installers available?', 'Windows、macOS、Linux 都可以下载了吗？', english), text('Windows x64 version {} is available. macOS and Linux (including ARM) installers have not been published yet. Their download entries will become available after the corresponding packages are verified and added.', '目前已接入 Windows x64 {} 安装包。macOS 与 Linux（含 ARM）安装包尚未发布；相应安装包完成验证并接入后，此页面将开放下载。', english).format(esc(CONFIG['version']))),
        (text('Can I change settings for each file?', '不同文件可以设置不同的打印参数吗？', english), text('Yes. Set the number of copies and portrait or landscape orientation for each file, or apply settings to selected files. Duplex and color options depend on the capabilities of the installed printer driver.', '可以。每个文件可以独立设置打印份数与横向、纵向，也可以对选中文件统一应用设置。双面和彩色等选项以所选打印机和驱动支持为准。', english)),
        (text('What does “submitted” mean?', '显示“已提交”，就代表纸张已经打印完成了吗？', english), text('Submitted means the operating system accepted the print job. Paper output still depends on the printer, its driver, paper and connection. Check the system print queue if a job does not produce output.', '“已提交”表示系统已接收该打印作业。实际纸张输出仍取决于打印机状态、驱动、纸张和连接；若未出纸，请检查系统打印队列。', english)),
    ]
    return '<div class="faq-list">' + ''.join('<details{}><summary>{}<span>＋</span></summary><p>{}</p></details>'.format(' open' if i == 0 else '', q, a) for i, (q, a) in enumerate(pairs)) + '</div>'


def homepage(page, english, data):
    download_page = 'en/downloads/index.html' if english else 'downloads/index.html'
    first = data['windows'][0] if data['windows'] else None
    cta = download_button(page, first, text('Download for Windows', '下载 Windows 版', english)) if first else '<a class="button primary" href="{}">{}</a>'.format(link(page, download_page), text('View downloads', '前往下载中心', english))
    return '''<section class="hero" id="product"><div class="hero-grid container"><div class="hero-copy"><a class="release-pill" href="{downloads}"><span class="online-dot"></span>BatchPrinter {version}<span class="pill-separator"></span>{release_label}{arrow}</a><h1>{headline}</h1><p class="hero-description">{description}</p><div class="hero-actions">{cta}<a class="text-link" href="{downloads}">{all_downloads}{arrow}</a></div><p class="hero-caption">{windows} Windows x64 <span>·</span> {version} <span>·</span> {size}</p><div class="other-platforms"><span>{also}</span><a href="{downloads}#macos" aria-label="macOS">{apple}</a><a href="{downloads}#linux" aria-label="Linux">{linux}</a><span class="coming-inline">{coming}</span></div></div>{mockup}</div></section>
    <div class="benefits container"><div>{folder}<span>{benefit_one}</span></div><div>{sliders}<span>{benefit_two}</span></div><div>{eye}<span>{benefit_three}</span></div><div>{printer}<span>{benefit_four}</span></div></div>
    <section class="section container" id="features"><div class="section-heading"><span class="eyebrow">MADE FOR YOUR WORKDAY</span><h2>{features_title}</h2><p>{features_description}</p></div>{features}<p class="feature-footnote">{feature_note}</p></section>
    <section class="workflow-section" id="how-it-works"><div class="container workflow-layout"><div class="workflow-intro"><span class="eyebrow">LESS REPETITION. MORE FOCUS.</span><h2>{workflow_title}</h2><p>{workflow_description}</p><a class="text-link" href="{guide}">{guide_label}{arrow}</a></div><ol class="steps"><li><span>01</span><div><h3>{step_one}</h3><p>{step_one_desc}</p></div></li><li><span>02</span><div><h3>{step_two}</h3><p>{step_two_desc}</p></div></li><li><span>03</span><div><h3>{step_three}</h3><p>{step_three_desc}</p></div></li></ol></div></section>
    <section class="section container" id="downloads"><div class="section-heading"><span class="eyebrow">YOUR WORKSPACE. YOUR PLATFORM.</span><h2>{download_title}</h2><p>{download_description}</p></div>{platforms}<div class="downloads-bottom"><span>{shield}{verify_label}</span><a class="text-link" href="{downloads}">{details_label}{arrow}</a></div></section>
    <section class="faq-section container" id="faq"><div><span class="eyebrow">A LITTLE HELP</span><h2>{faq_title}</h2><p>{faq_description}</p><a class="text-link" href="{guide}">{guide_label}{arrow}</a></div>{faqs}</section>
    <section class="closing-section container"><div><span class="eyebrow">MAKE ROOM FOR WHAT MATTERS</span><h2>{closing_title}</h2><p>{closing_description}</p></div><a class="button primary" href="{downloads}">{download_icon}{closing_button}{arrow}</a></section>'''.format(
        downloads=link(page, download_page), version=esc(CONFIG['version']), release_label=text('Windows installer available', 'Windows 安装包已就绪', english), arrow=icon('arrow'),
        headline=text('Less repetition.<br>More time <span>for you.</span>', '文件再多，<br>打印也能<span>从容一点。</span>', english),
        description=text('Bring PDF, Word, Excel and images into one print list. Preview your pages, set the details, and give repetitive printing a simpler workflow.', 'PDF、Word、Excel、图片，一次添加，统一安排。<br>从文件导入到预览打印，让繁琐的重复操作简单起来。', english),
        cta=cta, all_downloads=text('All downloads', '查看全部版本', english), windows=icon('windows'), size=('{} MB'.format(round(first['size_bytes'] / 1024 / 1024, 1)) if first else ''), also=text('Also planned for', '更多平台', english), apple=icon('apple'), linux=icon('linux'), coming=text('Coming later', '陆续开放', english), mockup=mockup(english), folder=icon('folder'), sliders=icon('sliders'), eye=icon('eye'), printer=icon('printer'), benefit_one=text('Multiple formats', '多种格式，统一管理', english), benefit_two=text('Individual settings', '独立参数，灵活设置', english), benefit_three=text('Print preview', '打印预览，心中有数', english), benefit_four=text('One batch, fewer clicks', '批量提交，减少重复', english), features_title=text('A smoother way to print.', '少一些来回，多一些高效。', english), features_description=text('Everything you need for the steps between a folder of files and a stack of paper.', '围绕每一次真实的打印需求，把常用的功能放在顺手的位置。', english), features=feature_cards(english), feature_note=text('Office rendering varies by document complexity. Available print options depend on your printer and driver.', 'Office 文件的还原效果取决于排版复杂程度；可用打印选项以打印机和驱动支持为准。', english), workflow_title=text('From a folder of files<br>to a simpler routine.', '从文件夹到纸张，<br>只需三步。', english), workflow_description=text('One clear workflow for the files you need to print.', '把重复的操作交给软件，<br>把注意力留给更重要的事。', english), guide=link(page, 'en/guide/index.html' if english else 'guide/index.html'), guide_label=text('Read the quick-start guide', '查看上手指南', english), step_one=text('Add your files', '添加文件', english), step_one_desc=text('Scan a folder or drag supported files into the list.', '扫描文件夹，或将需要打印的文件拖入清单。', english), step_two=text('Set and preview', '设置与预览', english), step_two_desc=text('Choose a printer, set copies and check the layout.', '选择打印机与份数，按需调整方向并预览排版。', english), step_three=text('Start your batch', '开始批量打印', english), step_three_desc=text('Submit the selected files and track their status.', '统一提交选中文件，查看每份文件的处理状态。', english), download_title=text('At home on your desktop.', '为你的电脑，选一个合适的版本。', english), download_description=text('Get the available Windows installer, or check the status of other platforms.', '下载适合你系统的安装包，从今天开始，让打印更轻松。', english), platforms=platform_cards(page, english, data), shield=icon('shield'), verify_label=text('Installer details and SHA-256 checksums', '提供安装包信息与 SHA-256 校验值', english), details_label=text('Visit the download center', '前往完整下载中心', english), faq_title=text('Good questions.<br>Clear answers.', '你可能还想了解。', english), faq_description=text('A few things to know before you get started.', '开始使用前，这里有一些实用解答。', english), faqs=faq(english), closing_title=text('Make printing the easy part.', '让打印简单一点，让工作从容一点。', english), closing_description=text('Your next batch starts with BatchPrinter.', '从下一次批量打印开始，给工作多一点轻松。', english), download_icon=icon('download'), closing_button=text('Get BatchPrinter', '立即下载 BatchPrinter', english))


def download_page(page, english, data):
    win = data.get('windows', [])
    notes = [text('Folder scanning and file drag-and-drop into one print list.', '支持扫描文件夹、拖入文件，集中管理待打印清单。', english), text('Per-file copies and page orientation, print preview and batch submission.', '支持逐文件份数、页面方向、打印预览与批量提交。', english), text('The Windows installer includes the required product runtime components.', 'Windows 安装包包含产品运行所需的组件。', english), text('Default installation location: C:\\Program Files\\BatchPrinter. Administrator permission is required.', '默认安装路径为 C:\\Program Files\\BatchPrinter，安装需要管理员权限。', english)]
    return '<section class="page-intro container"><span class="eyebrow">BATCHPRINTER DOWNLOADS</span><h1>{}</h1><p>{}</p></section><section class="container download-page-cards">{}<p class="download-disclaimer">{}</p></section><section class="release-section container" id="release-notes"><div><span class="eyebrow">RELEASE NOTES</span><h2>{}</h2><p>Windows x64 · {} · v{}</p></div><div class="release-content"><h3>{}</h3><ul>{}</ul><div class="notice">{}<br>{}</div></div></section><section class="section container compact-section"><div class="section-heading"><h2>{}</h2></div>{}</section>'.format(
        text('A simpler workflow starts here.', '下载，让打印更简单。', english), text('Choose your platform. Every available package includes a SHA-256 checksum.', '选择你的操作系统，获取安装包。已发布版本均提供 SHA-256 校验值。', english), platform_cards(page, english, data, True), text('Only Windows x64 is available today. macOS and Linux entries will open when verified packages are published.', '当前仅 Windows x64 提供已发布安装包。macOS、Linux 待安装包验证并发布后开放下载。', english), text('What’s in this release', '版本说明', english), esc(CONFIG['release_date']), esc(CONFIG['version']), text('BatchPrinter ', '批量打印 ', english) + esc(CONFIG['version']), ''.join('<li>' + item + '</li>' for item in notes), text('Known limitations: complex Office layouts, charts, headers and footers may not be fully reproduced. Preview important documents before printing.', '已知限制：复杂 Office 排版、图表、页眉和页脚可能无法完整还原，重要文件请先预览确认。', english), text('The current installer is unsigned. A submitted job means the system accepted it; it does not confirm physical paper output.', '当前安装包尚未进行代码签名。“已提交”仅代表系统接收作业，不代表实际纸张已输出。', english), text('Before you get started', '下载与使用常见问题', english), faq(english))


def guide_page(page, english, data):
    sections = [
        (text('1. Install BatchPrinter', '1. 下载并安装', english), text('Download the available installer from the download center. On Windows, run the x64 setup program with administrator permission. The default folder is C:\\Program Files\\BatchPrinter. You can uninstall from Windows Settings. If an older per-user version is installed, uninstall it first to avoid parallel copies.', '在下载中心获取 Windows x64 安装包，运行安装向导并授予管理员权限。默认安装位置为 C:\\Program Files\\BatchPrinter，也可在向导中更改。安装后可以从开始菜单启动，在系统应用管理中卸载。如果已有按当前用户安装的旧版，建议先卸载旧版，避免两份目录并存。', english)),
        (text('2. Add your files', '2. 建立打印清单', english), text('Select a local folder to scan, optionally including subfolders, or drag supported files from your file manager into the main window. The same path is deduplicated; files with the same name in different folders remain separate. PDF, DOC, DOCX, XLS, XLSX, JPG, JPEG, PNG, BMP, GIF, TIF and TIFF are accepted.', '选择本地文件夹进行扫描，可按需包含子文件夹；也可以从系统文件管理器拖入多个文件。相同路径会去重，不同目录中的同名文件分别保留。支持 PDF、DOC、DOCX、XLS、XLSX、JPG、JPEG、PNG、BMP、GIF、TIF、TIFF。', english)),
        (text('3. Choose settings and preview', '3. 设置参数并预览', english), text('Select a locally installed printer. Set copies and orientation for individual files or apply settings to selected files. Duplex and color options depend on the driver. Open a file’s preview to check pagination and layout. Complex Office formatting may not be fully reproduced.', '选择本机已安装的打印机。可以逐文件设置份数和方向，也可以对选中文件应用统一设置。单面、双面、黑白或彩色等选项以驱动支持为准。点击文件的预览入口检查分页与排版，复杂 Office 版式可能无法完整还原。', english)),
        (text('4. Start and monitor your batch', '4. 批量打印与状态检查', english), text('Select the files to print and start the batch. The program submits them to the selected system printer. “Submitted” means the operating system accepted the job. If no paper is produced, check the printer, paper supply and system print queue. Stopping a batch does not recall jobs already submitted.', '勾选需要打印的文件，点击开始批量打印。软件会向所选系统打印机逐个提交作业。“已提交”仅代表操作系统已接收；没有出纸时，请检查打印机、纸张和系统打印队列。停止本批不会撤回已经提交给系统的作业。', english)),
        (text('5. Verify your download', '5. 校验安装包', english), text('Compare the SHA-256 checksum on the download page with the checksum of your local file. On Windows, use Get-FileHash in PowerShell; on macOS, use shasum -a 256; on Linux, use sha256sum. A matching checksum verifies file consistency. It is not a code-signing certificate.', '将下载页面的 SHA-256 值与本地文件计算结果比较。Windows 可在 PowerShell 使用 Get-FileHash，macOS 使用 shasum -a 256，Linux 使用 sha256sum。校验值一致说明文件内容一致；校验值不等同于代码签名证书。', english)),
    ]
    cards = ''.join('<section class="guide-step" id="step-{}"><h2>{}</h2><p>{}</p>{}</section>'.format(i + 1, title, desc, '<pre><code>Get-FileHash .\\%s -Algorithm SHA256</code></pre>' % esc(data['windows'][0]['file']) if i == 4 and data.get('windows') else '') for i, (title, desc) in enumerate(sections))
    return '<section class="page-intro container"><span class="eyebrow">QUICK START GUIDE</span><h1>{}</h1><p>{}</p></section><div class="guide-layout container"><aside class="guide-toc"><span>{}</span>{}<a class="text-link" href="{}">{}{}</a></aside><article class="guide-content">{}<div class="notice">{}</div></article></div>'.format(text('Your first batch, step by step.', '第一次批量打印，从这里开始。', english), text('A practical guide from installation to print-queue checks.', '从安装、添加文件到打印检查，一步步完成你的第一批打印。', english), text('ON THIS PAGE', '本页内容', english), ''.join('<a href="#step-{}">{}</a>'.format(i + 1, title) for i, (title, _) in enumerate(sections)), link(page, 'en/downloads/index.html' if english else 'downloads/index.html'), text('Get the installer', '获取安装包', english), icon('arrow'), cards, text('Current verified release target: Windows x64. macOS and Linux packages are not yet available. Real printer output and complex Office layouts still depend on your local environment and document content.', '当前发布验证目标为 Windows x64，macOS 与 Linux（含 ARM）安装包尚未发布。真实打印效果与复杂 Office 排版仍需根据本机环境和文档内容检查。', english))


def privacy_page(page, english, data):
    return '<section class="page-intro container"><span class="eyebrow">WEBSITE PRIVACY</span><h1>{}</h1><p>{}</p></section><article class="legal-content container"><h2>{}</h2><p>{}</p><h2>{}</h2><p>{}</p><h2>{}</h2><p>{}</p><h2>{}</h2><p>{}</p></article>'.format(
        text('A clear view of this website.', '网站隐私说明', english), text('This notice describes the download website in its current configuration.', '本说明适用于当前配置下的 BatchPrinter 下载网站。', english), text('No website account required', '无需注册网站账号', english), text('This static website has no account registration, comment form, contact form or payment system. Downloading does not require you to submit a name, email address or document.', '本静态网站未设置账号注册、评论、联系表单或支付功能。下载软件不要求提交姓名、邮箱或文档。', english), text('Browser storage and third-party resources', '浏览器存储与外部资源', english), text('The website does not set tracking cookies, use local storage, load third-party analytics or fetch external web fonts. The language switch is a link to a separate static page.', '本站页面不设置跟踪 Cookie，不使用本地存储，不加载第三方统计脚本或外部字体。语言切换通过独立静态页面链接完成。', english), text('Hosting and download requests', '托管与下载请求', english), text('The hosting provider and any configured download provider may process connection data such as IP address, browser information, request paths and timestamps to deliver the website and files. Their applicable terms also apply.', '网站托管服务商，以及配置后的下载服务商，可能为提供页面和文件传输而处理 IP 地址、浏览器信息、请求路径和时间等连接信息，相关处理还适用对应服务商的条款。', english), text('Software behavior', '软件本身的数据处理', english), text('This notice covers the website. It does not make promises about every installed-software behavior. Check the software’s accompanying documentation and runtime logs for details about the application.', '本说明描述网站页面的数据处理，不代替安装软件本身的隐私政策或许可协议。软件行为请以随附文档和实际运行情况为准。', english))


def render(page, kind, english, data):
    en_prefix = 'en/' if english else ''
    home = en_prefix + 'index.html'
    downloads = en_prefix + 'downloads/index.html'
    guide = en_prefix + 'guide/index.html'
    privacy = en_prefix + 'privacy/index.html'
    other = page[3:] if english else 'en/' + page
    titles = {
        'home': text('BatchPrinter — Batch Printing for PDF, Word, Excel & Images', 'BatchPrinter 批量打印助手官网 - PDF、Word、Excel、图片批量打印软件下载', english),
        'downloads': text('Download BatchPrinter — Windows, macOS & Linux', '下载中心 - Windows / macOS / Linux - BatchPrinter 批量打印助手', english),
        'guide': text('Quick Start Guide — BatchPrinter', '使用指南 - 批量添加、预览与打印 - BatchPrinter 批量打印助手', english),
        'privacy': text('Website Privacy — BatchPrinter', '网站隐私说明 - BatchPrinter 批量打印助手', english),
    }
    descriptions = {
        'home': text('Simplify batch printing for PDF, Word, Excel and images. Get BatchPrinter for Windows x64, explore print preview and per-file settings, and check macOS and Linux release availability.', 'BatchPrinter 批量打印助手，集中管理 PDF、Word、Excel 和图片，支持文件夹扫描、逐文件打印设置、预览与批量提交。下载 Windows x64 安装包，了解 macOS、Linux 发布进度。', english),
        'downloads': text('Download the BatchPrinter Windows x64 installer with SHA-256 verification. View version details, release notes and the availability of macOS and Linux (including ARM) installers.', 'BatchPrinter 官方下载中心，提供 Windows x64 安装包、文件大小、SHA-256 校验与版本说明，以及 macOS 和 Linux 安装包发布状态。', english),
        'guide': text('Learn how to install BatchPrinter, add files, set copies and orientation, preview documents, submit print batches and verify installer checksums.', '了解 BatchPrinter 批量打印助手的安装、文件导入、打印机选择、份数与方向设置、打印预览、批量打印及安装包校验方法。', english),
        'privacy': text('Privacy information for the BatchPrinter download website, including browser storage, analytics and hosting requests.', '了解 BatchPrinter 下载网站的账号、Cookie、浏览器存储、外部资源和托管请求处理情况。', english),
    }
    body = {'home': homepage, 'downloads': download_page, 'guide': guide_page, 'privacy': privacy_page}[kind](page, english, data)
    origin = CONFIG.get('site_url', '').rstrip('/')
    absolute = origin + route(page)
    metadata = ''
    if origin:
        metadata = '<link rel="canonical" href="{url}"><link rel="alternate" hreflang="zh-CN" href="{zh}"><link rel="alternate" hreflang="en" href="{en}"><link rel="alternate" hreflang="x-default" href="{zh}"><meta property="og:url" content="{url}"><meta property="og:image" content="{origin}/assets/social-card.svg">'.format(url=esc(absolute), zh=esc(origin + route(page[3:] if english else page)), en=esc(origin + route(page if english else 'en/' + page)), origin=esc(origin))
    schema = {'@context': 'https://schema.org', '@type': 'WebSite' if kind == 'home' else 'WebPage', 'name': titles[kind], 'description': descriptions[kind], 'inLanguage': 'en' if english else 'zh-CN'}
    if origin:
        schema['url'] = absolute
    if kind == 'home':
        schema = {'@context': 'https://schema.org', '@graph': [schema, {'@type': 'SoftwareApplication', 'name': 'BatchPrinter', 'applicationCategory': 'UtilitiesApplication', 'operatingSystem': 'Windows', 'softwareVersion': CONFIG['version'], 'description': descriptions[kind]}]}
    badge = ''
    if CONFIG.get('icp_number'):
        badge += '<a href="https://beian.miit.gov.cn/" rel="noopener noreferrer">' + esc(CONFIG['icp_number']) + '</a>'
    if CONFIG.get('public_security_number'):
        badge += '<span>' + esc(CONFIG['public_security_number']) + '</span>'
    return '''<!doctype html>
<html lang="{lang}"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>{title}</title><meta name="description" content="{description}"><meta name="robots" content="index,follow,max-image-preview:large"><meta name="theme-color" content="#2563eb"><meta property="og:type" content="website"><meta property="og:site_name" content="BatchPrinter"><meta property="og:title" content="{title}"><meta property="og:description" content="{description}"><meta property="og:locale" content="{locale}"><meta name="twitter:card" content="summary_large_image">{metadata}<link rel="icon" type="image/svg+xml" href="{favicon}"><link rel="stylesheet" href="{css}"><script src="{js}" defer></script><script type="application/ld+json">{schema}</script></head>
<body data-language="{lang}"><a class="skip-link" href="#main">{skip}</a><header class="site-header"><div class="header-inner container"><a class="brand" href="{home}" aria-label="BatchPrinter {home_label}"><span class="brand-mark">{printer}</span><span>BatchPrinter<small>{brand_caption}</small></span></a><nav class="main-nav" id="main-nav" aria-label="{navigation}"><a class="{home_active}" href="{home}">{product_label}</a><a href="{features}">{feature_label}</a><a class="{downloads_active}" href="{downloads}">{download_label}</a><a class="{guide_active}" href="{guide}">{guide_label}</a></nav><div class="header-actions"><a class="language-switch" href="{other}" lang="{other_lang}" aria-label="{language_label}">{globe}<span>{language}</span></a><a class="button primary header-download" href="{downloads}">{download_label}{arrow}</a><button class="menu-toggle" aria-controls="main-nav" aria-expanded="false" aria-label="{menu_label}" type="button">{menu}</button></div></div></header>
<main id="main">{body}</main>
<footer class="site-footer"><div class="footer-main container"><div class="footer-brand"><a class="brand" href="{home}"><span class="brand-mark">{printer}</span><span>BatchPrinter<small>{brand_caption}</small></span></a><p>{footer_slogan}</p></div><div><h3>{product_label}</h3><a href="{features}">{feature_label}</a><a href="{downloads}">{download_label}</a><a href="{release_notes}">{release_notes_label}</a></div><div><h3>{resources}</h3><a href="{guide}">{guide_label}</a><a href="{faq}">{faq_label}</a><a href="{privacy}">{privacy_label}</a></div><div><h3>{platforms_label}</h3><a href="{downloads}#windows">Windows</a><a href="{downloads}#macos">macOS <span>· {pending}</span></a><a href="{downloads}#linux">Linux <span>· {pending}</span></a></div></div><div class="footer-bottom container"><span>© 2026 BatchPrinter. {rights}</span><div>{badge}<a href="{other}">{language_footer}{arrow}</a></div></div></footer><div class="toast" id="toast" role="status" aria-live="polite"></div></body></html>'''.format(
        lang='en' if english else 'zh-CN', title=esc(titles[kind]), description=esc(descriptions[kind]), locale='en_US' if english else 'zh_CN', metadata=metadata, favicon=link(page, 'assets/favicon.svg'), css=link(page, 'assets/style.css'), js=link(page, 'assets/main.js'), schema=json.dumps(schema, ensure_ascii=False).replace('<', '\\u003c'), skip=text('Skip to content', '跳转到主要内容', english), home=link(page, home), home_label=text('Home', '首页', english), printer=icon('printer'), brand_caption=text('BATCH PRINTING, SIMPLIFIED', '批量打印助手', english), navigation=text('Main navigation', '主导航', english), home_active='active' if kind == 'home' else '', downloads_active='active' if kind == 'downloads' else '', guide_active='active' if kind == 'guide' else '', product_label=text('Product', '产品介绍', english), features=link(page, home) + '#features', feature_label=text('Features', '功能特色', english), downloads=link(page, downloads), download_label=text('Downloads', '下载中心', english), guide=link(page, guide), guide_label=text('Quick start', '使用指南', english), other=link(page, other), other_lang='zh-CN' if english else 'en', language_label=text('Switch to Chinese', 'Switch to English', english), language=text('中文', 'EN', english), globe=icon('globe'), arrow=icon('arrow'), menu_label=text('Toggle navigation', '展开或收起导航', english), menu=icon('menu'), body=body, footer_slogan=text('Less busywork.<br>More time for what matters.', '把重复留给软件，<br>把时间留给自己。', english), release_notes=link(page, downloads) + '#release-notes', release_notes_label=text('Release notes', '版本说明', english), resources=text('Resources', '帮助与支持', english), faq=link(page, home) + '#faq', faq_label=text('Frequently asked questions', '常见问题', english), privacy=link(page, privacy), privacy_label=text('Website privacy', '网站隐私说明', english), platforms_label=text('Platforms', '支持平台', english), pending=text('Coming later', '待发布', english), rights=text('All rights reserved.', '保留所有权利。', english), badge=badge, language_footer=text('简体中文', 'English', english))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--site-url', help='Public HTTPS origin for canonical URLs and sitemap')
    args = parser.parse_args()
    if args.site_url:
        CONFIG['site_url'] = args.site_url.rstrip('/')
    origin = CONFIG.get('site_url', '').rstrip('/')
    if origin:
        parsed = urlparse(origin)
        if parsed.scheme != 'https' or not parsed.netloc or parsed.path not in ('', '/') or parsed.query or parsed.fragment or parsed.username:
            raise ValueError('site_url must be an HTTPS origin without a path, query or credentials')
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / 'assets').mkdir(exist_ok=True)
    for asset in (ROOT / 'assets').iterdir():
        if asset.is_file():
            if asset.suffix == '.svg':
                (OUT / 'assets' / asset.name).write_text(brand_document(asset.read_text(encoding='utf-8')), encoding='utf-8')
            else:
                shutil.copy2(str(asset), str(OUT / 'assets' / asset.name))
    data = releases()
    pages = []
    for english in (False, True):
        for kind in ('home', 'downloads', 'guide', 'privacy'):
            page = ('en/' if english else '') + ('' if kind == 'home' else kind + '/') + 'index.html'
            dest = OUT / page
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_text(brand_document(render(page, kind, english, data)), encoding='utf-8')
            pages.append(page)
    (OUT / 'releases.json').write_text(json.dumps({'version': CONFIG['version'], 'date': CONFIG['release_date'], 'platforms': data}, ensure_ascii=False, indent=2), encoding='utf-8')
    robots = 'User-agent: *\nAllow: /\nDisallow: /releases/\n'
    if origin:
        robots += '\nSitemap: ' + origin + '/sitemap.xml\n'
        sitemap = '<?xml version="1.0" encoding="UTF-8"?>\n<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">\n' + ''.join('  <url><loc>{}</loc></url>\n'.format(esc(origin + route(page))) for page in pages) + '</urlset>\n'
        (OUT / 'sitemap.xml').write_text(sitemap, encoding='utf-8')
    elif (OUT / 'sitemap.xml').exists():
        (OUT / 'sitemap.xml').unlink()
    (OUT / 'robots.txt').write_text(robots, encoding='utf-8')
    (OUT / '404.html').write_text('<!doctype html><html lang="zh-CN"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>页面未找到 - BatchPrinter</title><meta name="robots" content="noindex"><link rel="stylesheet" href="/assets/style.css"><body class="not-found"><h1>404 · 页面未找到 / Page not found</h1><p>这个地址可能已经变更。</p><a href="/">返回 BatchPrinter 首页 / Back to homepage →</a></body></html>', encoding='utf-8')
    current_files = {item['file'] for items in data.values() for item in items if not item.get('url')}
    for previous in (OUT / 'releases').glob('*'):
        if previous.is_file() and previous.name not in current_files:
            previous.unlink()
    print('Built {} static pages in {}'.format(len(pages), OUT))
    print('Available installers: ' + ', '.join('{}: {}'.format(k, len(v)) for k, v in data.items()))


if __name__ == '__main__':
    main()
