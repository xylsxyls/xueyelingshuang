"""Measure the uncompressed S/W runtime closure; this does not claim compiled C savings."""
import argparse
import hashlib
import json
from pathlib import Path


def measure(project):
    groups = {'S': [], 'W': []}
    development = []
    config = json.loads((project / 'project.config.json').read_text(encoding='utf-8-sig'))
    exclude = config.get('packOptions', {}).get('ignore', [])
    excluded_files = {entry['value'] for entry in exclude if entry['type'] == 'file'}
    excluded_folders = tuple(entry['value'].rstrip('/') + '/' for entry in exclude if entry['type'] == 'folder')
    for file in sorted(project.rglob('*')):
        if not file.is_file(): continue
        relative = file.relative_to(project).as_posix()
        if relative in {'project.config.json', 'project.private.config.json'} or relative in excluded_files or relative.startswith(excluded_folders):
            development.append(dict(file=relative, bytes=file.stat().st_size))
            continue
        sdk = relative.startswith('cache/')
        groups['W' if sdk else 'S'].append(dict(file=relative, bytes=file.stat().st_size, sha256=hashlib.sha256(file.read_bytes()).hexdigest()))
    return dict(scheme='S+W', compiledCandidate='NOT_VERIFIED', compressionUsedForComparison=False, development=development,
                groups=groups, totals={key: sum(file['bytes'] for file in files) for key, files in groups.items()})


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--project', type=Path, required=True)
    parser.add_argument('--output', type=Path)
    args = parser.parse_args()
    result = measure(args.project.resolve())
    if args.output: args.output.write_bytes(json.dumps(result, indent=2).encode('utf-8'))
    print(json.dumps(dict(totals=result['totals'], files={key: len(value) for key, value in result['groups'].items()}, development=result['development'], scheme=result['scheme'])))