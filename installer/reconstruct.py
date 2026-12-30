"""Reconstruct the fixed release from owned game archives, in bounded batches.

Only a fresh staging directory is accepted. It is not playable until the caller
verifies the final inventory and publishes it. No saves or profiles are read.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import stat
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from threading import Lock

ROOT = Path(__file__).resolve().parents[1]


def plain(path):
    path = Path(os.path.abspath(path))
    for p in (path, *path.parents):
        if p.is_symlink() or (p.exists() and getattr(p.stat(), 'st_file_attributes', 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT):
            raise ValueError('Linked path refused')
    return path


def child(root, relative):
    if not re.fullmatch(r'[a-zA-Z0-9_./-]+', relative):
        raise ValueError('Invalid relative file path')
    for part in relative.split('/'):
        if part in ('', '.', '..') or part.endswith(('.', ' ')) or re.fullmatch(r'(?i:con|prn|aux|nul|com[0-9]|lpt[0-9])(?:\..*)?', part):
            raise ValueError('Invalid relative file component')
    return plain(root / relative)


def sha(path):
    with plain(path).open('rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def plan(name):
    return json.loads((ROOT/'data'/('release-'+name+'-227.json')).read_text(encoding='utf-8-sig'))


def check_game(root, name, builds):
    # An entire version must match. Never combine headers from two builds.
    failures = []
    for build in builds:
        if not build['sources'] or not build['archiveSizes']:
            raise ValueError('Missing source fingerprints')
        for row in build['sources'] + build['archiveSizes']:
            path = child(root, row['path'])
            if (not path.is_file() or path.stat().st_size != row['size'] or
                ('sha256' in row and sha(path) != row['sha256'])):
                failures.append(row['path'])
                break
        else:
            return
    raise ValueError(f"{name} files do not match a supported build. Check {', '.join(dict.fromkeys(failures))}.")


class Builder:
    def __init__(self, er, nr, output, toolchain, previous=None):
        manifest=json.loads((ROOT/'payload-manifest.json').read_text(encoding='utf-8'))
        if sha(ROOT/'data/content-update.json')!=manifest['recipeSha256']:
            raise ValueError('Content recipe mismatch. Extract a fresh copy of the ZIP.')
        for name,digest in json.loads((ROOT/'data/content-update.json').read_text(encoding='utf-8'))['patches'].items():
            if sha(child(ROOT/'data/patches',name))!=digest:
                raise ValueError('Invalid update recipe '+name)
        self.games = {'ER': plain(er), 'NR': plain(nr)}
        self.output = plain(output)
        supported=json.loads((ROOT/'installer/supported-games.json').read_text(encoding='utf-8-sig'))
        er_builds = [dict(sources=supported['sources']['eldenRing'],
                          archiveSizes=supported['archiveSizes']['eldenRing'])]
        er_builds.extend(supported.get('additionalEldenRingBuilds', []))
        check_game(self.games['ER'], 'Elden Ring', er_builds)
        check_game(self.games['NR'], 'Nightreign', [dict(
            sources=supported['sources']['nightreign'],
            archiveSizes=supported['archiveSizes']['nightreign'])])
        sys.path.insert(0,str(ROOT/'tools'))
        from build_release_runtime_data import control_order, CONFIG_SHA
        control_order()  # Refuse damaged installer configuration before any reconstruction.
        print('Facial configuration SHA256: '+CONFIG_SHA, flush=True)
        print('Facial processing: bundled face-control-config.json', flush=True)
        self.tools = json.loads(plain(toolchain).read_text(encoding='utf-8-sig'))
        if self.output.exists() or any(self.output.is_relative_to(p) or p.is_relative_to(self.output) for p in self.games.values()):
            raise ValueError('Choose a fresh staging folder separate from the games')
        for name in ('data', 'bodies', 'hair'):
            if not self.tools.get(name) or not isinstance(self.tools[name], list):
                raise ValueError('Missing asset tool: '+name)
            self.tools[name]=[str(plain(ROOT/p if not Path(p).is_absolute() else p)) for p in self.tools[name]]
            for p in self.tools[name]:
                if not plain(p).is_file(): raise ValueError('Missing toolchain file')
        self.defs = {g: plain(ROOT/self.tools[g.lower()+'Definitions']) for g in self.games}
        self.sources = {(r['game'], r['path']): r for r in plan('sources')['files']}
        self.expected = {r['path']: r for r in plan('mod-outputs')['files']}
        self.expected.update({r['path']: r for r in plan('runtime-inputs')['files']})
        if len(self.expected) != 1974 or len(self.sources) != 1082:
            raise ValueError('Incomplete release recipe')
        required=2*1024**3+sum(r['size'] for r in self.expected.values())+2*1024**3
        existing=self.output.parent
        while not existing.exists():existing=existing.parent
        if shutil.disk_usage(existing).free<required:
            raise ValueError(f'Not enough disk space; need {required/1024**3:.1f} GiB for generated files and scratch space')
        self.output.mkdir()
        self.work = self.output/'_work'
        self.work.mkdir()
        self.sequence = 0
        self.sequence_lock = Lock()
        self.published = set()
        sys.path.insert(0,str(ROOT/'installer'))
        from reuse import AssetCache
        self.cache=AssetCache(self,previous,manifest,plain,child,sha)
        self.finished=set()

    def cached_group(self, names, label):
        # Update recipes read only their own baseline output. All members of
        # a conversion batch must match before we can skip the whole batch.
        if not names or not self.cache.reuse(names):return False
        self.published.update(names)
        self.finished.update(names)
        print(f'Reused {label} ({len(names)} files)',flush=True)
        return True

    def new(self, label):
        with self.sequence_lock:
            self.sequence += 1
            return self.work/f'{self.sequence:04d}-{label}'

    def run(self, *args, tool='data'):
        command = [*self.tools[tool], *map(str, args)]
        log_path=self.new('conversion').with_suffix('.log')
        with log_path.open('x', encoding='utf-8') as log:
            result = subprocess.run(command, cwd=ROOT, stdout=log, stderr=subprocess.STDOUT,
                                    creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
        if result.returncode:
            raise RuntimeError('Asset conversion failed: '+str(args[0])+'; see staging _work/'+log_path.name)

    def clean(self, path):
        path = plain(path)
        if path.parent != self.work or not re.fullmatch(r'\d{4}-[a-z0-9-]+', path.name):
            raise ValueError('Cleanup outside owned scratch directory refused')
        # Refuse links anywhere in the exact scratch tree before removing it.
        for base, dirs, files in os.walk(path, followlinks=False):
            plain(base)
            for name in dirs+files: plain(Path(base)/name)
        shutil.rmtree(path)

    def extract(self, game, names):
        names = sorted(set(names))
        rows = [self.sources[(game, name)] for name in names]
        request = self.new('request').with_suffix('.json')
        request.write_text(json.dumps([dict(path=r['path'], sha256=r['sha256']) for r in rows]))
        folder = self.new('original-'+game.lower())
        self.run('release-extract', game, self.games[game], request, folder)
        request.unlink()
        return folder

    def publish_file(self, source, relative):
        destination = child(self.output, relative)
        row = self.expected.get(relative)
        if row is None or relative in self.published or destination.exists():
            raise ValueError('Unexpected or duplicate generated file: '+relative)
        if plain(source).stat().st_size != row['size'] or sha(source) != row['sha256']:
            raise ValueError('Generated file differs from tested build: '+relative)
        destination.parent.mkdir(parents=True, exist_ok=True)
        source.replace(destination)
        self.published.add(relative)

    def publish(self, folder, prefix='mod'):
        for path in sorted((folder/prefix).rglob('*')):
            plain(path)
            if path.is_file(): self.publish_file(path, path.relative_to(folder).as_posix())

    def convert(self, *args, tool='data', prefix='mod'):
        output = self.new('converted')
        self.run(*args, output, tool=tool)
        self.publish(output, prefix)
        self.clean(output)

    def repair(self, current, *args, output_before_input=False):
        destination = self.new('repaired')
        self.run(*args, *([destination, current] if output_before_input else [current, destination]))
        (destination/'mod/parts').mkdir(parents=True, exist_ok=True)
        for source in (current/'mod/parts').iterdir():
            target = destination/'mod/parts'/source.name
            if not target.exists(): source.replace(target)
        self.clean(current)
        return destination

    def armor_piece(self,row,originals,template,executor):
        nr=self.games['NR']
        prefix,gender,model=Path(row['target']).name.split('.')[0].split('_')
        current=self.new('armor')
        if row['cloth']:
            seed=self.new('seed');target=child(seed,'mod/'+row['target'])
            target.parent.mkdir(parents=True);target.touch()
            self.run('cloth-verbatim',nr,originals,template,seed,current);self.clean(seed)
        else:self.run('release-armor-piece',nr,originals/row['source'],template,prefix,model,gender,current)
        if prefix=='bd':
            current=self.repair(current,'add-dummies',nr,template,output_before_input=True)
            current=self.repair(current,'executor-attachment',nr,executor)
            current=self.repair(current,'repair-weapon-storage',nr)
            current=self.repair(current,'repair-inactive-attachments',nr,template)
        self.publish(current);self.clean(current)

    def build(self):
        nr, er = self.games['NR'], self.games['ER']
        native = self.extract('NR', ['parts/bd_m_5000.partsbnd.dcx', 'parts/bd_m_5070.partsbnd.dcx', 'material/allmaterial.matbinbnd.dcx'])
        template, executor = native/'parts/bd_m_5000.partsbnd.dcx', native/'parts/bd_m_5070.partsbnd.dcx'
        pieces = [r for r in plan('armor')['pieces'] if not self.cache.reuse(['mod/'+out['path'] for out in r['outputs']],baseline=True)]
        print(f'Armor pairs to convert: {len(pieces)}',flush=True)
        for start in range(0, len(pieces), 20):
            batch = pieces[start:start+20]
            originals = self.extract('ER', [r['source'] for r in batch])
            with ThreadPoolExecutor(max_workers=3) as workers:
                list(workers.map(lambda row:self.armor_piece(row,originals,template,executor),batch))
            self.clean(originals)
            print(f'Armor: {min(start+20, len(pieces))}/{len(pieces)} verified', flush=True)

        copies = [r for r in plan('original-copies')['files'] if not self.cache.reuse(['mod/'+r['target']],baseline=True)]
        for game in ('ER', 'NR'):
            rows = [r for r in copies if r['game'] == game]
            for start in range(0, len(rows), 20):
                batch = rows[start:start+20]
                originals = self.extract(game, [r['source'] for r in batch])
                for row in batch: self.publish_file(originals/row['source'], 'mod/'+row['target'])
                self.clean(originals)
        print('Original asset imports verified', flush=True)

        self.build_remaining(native)

    def build_remaining(self, native):
        nr, er = self.games['NR'], self.games['ER']
        template, executor = native/'parts/bd_m_5000.partsbnd.dcx', native/'parts/bd_m_5070.partsbnd.dcx'

        if not self.cached_group(['mod/parts/'+r['part']+'.partsbnd.dcx' for r in plan('bodies')['sourceRecords']]+[n for n in self.expected if re.fullmatch(r'mod/parts/bd_[mf]_910[01](_l)?[.]partsbnd[.]dcx',n)],'bodies and attachments'):
            body_names = [r['source'] for r in plan('bodies')['sourceRecords']]
            originals = self.extract('ER', body_names+['parts/lg_m_0000.partsbnd.dcx','parts/hd_m_1570.partsbnd.dcx','parts/common_body.tpf.dcx','material/allmaterial.matbinbnd.dcx'])
            male = self.new('male-body')
            self.run('port-armor', nr, originals, native, male, '--tarnished-base-body')
            self.convert('release-bodies', nr, originals, template, male/'mod/parts/fc_m_0000.partsbnd.dcx', originals/'parts/common_body.tpf.dcx', tool='bodies')
            donor = self.new('torso-donor')
            self.run('port-armor', nr, originals, native, donor, '--tarnished-body')
            current = self.new('torso')
            self.run('release-torso', nr, donor/'mod/parts/bd_m_9100.partsbnd.dcx', current)
            current = self.repair(current, 'add-dummies', nr, template, output_before_input=True)
            current = self.repair(current, 'executor-attachment', nr, executor)
            self.publish(current)
            for folder in (current, donor, male, originals, native): self.clean(folder)
        else:self.clean(native)
        if not self.cached_group(['mod/parts/hr_a_0113.partsbnd.dcx'],'hair'):
            originals = self.extract('ER', ['parts/hr_a_0113.partsbnd.dcx'])
            self.convert('release-convert', nr, originals/'parts/hr_a_0113.partsbnd.dcx', tool='hair')
            self.clean(originals)
        print('Bodies, attachment carriers and hair verified', flush=True)

        if not self.cached_group(['mod/'+n for n in plan('ui')['outputs']],'menu textures'):
            originals = {g:self.extract(g, list(plan('ui')[g.lower()])) for g in ('ER','NR')}
            self.convert('release-ui', nr, originals['ER'], originals['NR'])
            for folder in originals.values(): self.clean(folder)
        for label, command in [('materials','release-materials'), ('menu-messages','release-messages'), ('item-messages','release-messages')]:
            rows = plan(label)['sources']
            originals = {g:self.extract(g, [r['path'] for r in rows if r['game']==g]) for g in ('ER','NR')}
            paths = [originals[r['game']]/r['path'] for r in rows]
            output = self.new('converted')
            if command == 'release-materials': self.run(command, nr, output, *paths)
            else: self.run(command, nr, label.split('-')[0], output, *paths)
            self.publish(output); self.clean(output)
            for folder in originals.values(): self.clean(folder)

        originals = self.extract('NR', ['action/script/c0000.hks'])
        current = self.new('hks')
        self.run('hks-patch', originals/'action/script/c0000.hks', current, 1, 2, 5, 1)
        for command in ('hks-startup-bridge','hks-parry-cleanup'):
            dest=self.new('hks');self.run(command,current/'mod/action/script/c0000.hks',dest)
            self.clean(current);current=dest
        self.publish(current);self.clean(current);self.clean(originals)

        self.build_menus_and_runtime()

    def build_menus_and_runtime(self):
        nr, er = self.games['NR'], self.games['ER']
        original_nr=self.extract('NR',['script/talk/m10_00_00_00.talkesdbnd.dcx','msg/engus/menu_dlc01.msgbnd.dcx'])
        original_er=self.extract('ER',['script/talk/m11_10_00_00.talkesdbnd.dcx'])
        current=self.new('talk')
        self.run('release-talk-base',nr,original_nr/'script/talk/m10_00_00_00.talkesdbnd.dcx',original_er/'script/talk/m11_10_00_00.talkesdbnd.dcx',original_nr/'msg/engus/menu_dlc01.msgbnd.dcx',current)
        for command, extra in [
            ('armor-menu-tree',[10008000,ROOT/'data/release-armor-menu-227.json']),
            ('debug-menu',[]),('stats-menu',[10008000]),
            # Generate the checked 227 baseline first. The expanded lists belong
            # to the matching content update, which also changes the item labels.
            ('weapon-menu',[10008000,ROOT/'data/release-starting-weapons-base-227.json',ROOT/'data/release-dormant-powers-base-227.json']),
            ('everdark-menu',[10008440]),('preset-menu',[])]:
            dest=self.new('talk');self.run(command,nr,current,*extra,dest)
            self.clean(current);current=dest
        relative='mod/script/talk/m10_00_00_00.talkesdbnd.dcx'
        self.publish_file(current/relative,relative)
        for folder in (current,original_nr,original_er):self.clean(folder)
        self.convert('release-regulation',nr,nr/'regulation.bin',self.defs['NR'],er/'regulation.bin',self.defs['ER'])
        if not self.cached_group([r['path'] for r in plan('duchess')['files']],'character meshes'):
            originals=self.extract('NR',[r['source'] for r in plan('duchess')['files']])
            self.convert('release-duchess-assets',nr,originals)
            self.clean(originals)
        print('Menus, materials, parameters and combat scripts verified',flush=True)

        if not self.cached_group([n for n in self.expected if n.startswith('natives/')],'appearance data'):
            originals=self.extract('ER',[r['source'] for r in plan('geometry')['records']]+['facegen/facegen.fgbnd.dcx'])
            morphs=self.new('morphs')
            self.run('release-morph-inputs',nr,originals,originals/'facegen/facegen.fgbnd.dcx',er/'regulation.bin',self.defs['ER'],morphs)
            self.clean(originals)
            sys.path.insert(0,str(ROOT/'tools'))
            from build_release_runtime_data import build
            geometry=self.new('geometry');build(morphs,geometry)
            self.publish(geometry,'natives');self.clean(geometry);self.clean(morphs)
            originals=self.extract('NR',['chr/c0000.chrbnd.dcx'])
            self.convert('release-appearance-reference',nr,er/'regulation.bin',self.defs['ER'],originals/'chr/c0000.chrbnd.dcx',prefix='natives')
            self.clean(originals)
        if self.published != set(self.expected):raise ValueError('Incomplete generated installation')
        for name,row in self.expected.items():
            if name in self.finished:row=self.cache.inventory[name]
            p=child(self.output,name)
            if p.stat().st_size!=row['size'] or sha(p)!=row['sha256']:raise ValueError('Final verification failed: '+name)
        print('Verified all 1,918 base mod files and 56 renderer inputs',flush=True)


def update(builder):
    from pathlib import Path
    print('Checking original assets for content update', flush=True)
    plan=json.loads((ROOT/'data/content-update.json').read_text(encoding='utf-8'))
    dest=builder.output/'mod'
    missing={n:r for n,r in plan['outputs'].items() if r['path'] not in builder.finished and not builder.cache.reuse([r['path']])}
    print(f'Content updates to build: {len(missing)} of {len(plan["outputs"])}',flush=True)
    if not missing:return
    recipe=builder.new('patches')
    recipe.mkdir()
    required=set()
    for name,row in missing.items():
        leaf=name.replace('/','_')+'.diff'
        source=child(ROOT/'data/patches',leaf)
        if sha(source)!=plan['patches'][leaf]:raise ValueError('Recipe mismatch '+name)
        shutil.copyfile(source,child(recipe,leaf))
        required.update(plan['inputs'][name])
    orig=builder.new('originals')
    orig.mkdir()
    for game in ['NR','ER']:
        rows=[r for r in plan['sources'][game] if game+'/'+r['path'] in required]
        if not rows:continue
        request=builder.new('update-request').with_suffix('.json')
        request.write_text(json.dumps(rows))
        builder.run('release-extract',game,builder.games[game],request,orig/game)
        print('Verified original '+game+' inputs',flush=True)
    stage=builder.new('reconstructed')
    command=[builder.tools['data'][0],str(ROOT/'support/tools/Update.dll'),str(recipe),str(orig),str(dest),str(stage),str(builder.games['NR'])]
    subprocess.run(command,cwd=ROOT,check=True,creationflags=getattr(subprocess,'CREATE_NO_WINDOW',0))
    for key,row in missing.items():
        p=child(stage,key)
        if p.stat().st_size!=row['size'] or sha(p)!=row['sha256']:
            raise ValueError('Update output mismatch '+key)
    for key in missing:
        target=child(dest,key)
        target.parent.mkdir(parents=True,exist_ok=True)
        child(stage,key).replace(target)
    builder.clean(orig)
    builder.clean(stage)
    print('Verified update from original game archives',flush=True)

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--elden-ring',required=True,type=Path)
    parser.add_argument('--nightreign',required=True,type=Path)
    parser.add_argument('--output',required=True,type=Path)
    parser.add_argument('--toolchain',required=True,type=Path)
    parser.add_argument('--previous',type=Path)
    a=parser.parse_args()
    builder=Builder(a.elden_ring,a.nightreign,a.output,a.toolchain,a.previous)
    if builder.cache.full():sys.exit(0)
    builder.build()
    update(builder)
