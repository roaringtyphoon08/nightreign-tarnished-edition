"""Only the new release inventory can authorize a reusable file."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os,shutil,json

class AssetCache:
    def __init__(self, builder, root, manifest, plain, child, sha):
        self.matches=set()
        self.enabled=False
        self.builder=builder
        self.child=child
        self.sha=sha
        self.inventory={r['path']:r for r in manifest['files'] if r['path'].startswith('mod/') or
             r['path'].startswith(('natives/faces/','natives/styles/')) or r['path'] in (
             'natives/appearance-reference.bin','natives/face-runtime-data.bin','natives/brow-runtime-data.bin','natives/lash-runtime-data.bin')}
        if not root:return
        try:
            self.root=plain(root)
            if any(self.root==v or self.root.is_relative_to(v) or v.is_relative_to(self.root) for v in [builder.output,*builder.games.values()]):
                raise ValueError('Choose a separate installation')
            receipt=child(self.root,'install-receipt.json')
            if receipt.stat().st_size>4*1024**2:raise ValueError('Unexpected receipt size')
            prior=json.loads(receipt.read_text('utf-8-sig'))
            if prior.get('schemaVersion')!=1 or not isinstance(prior.get('files'),list):raise ValueError('Invalid receipt')
        except (OSError,ValueError,AttributeError):
            print('Previous install unavailable. Rebuilding from original games.',flush=True)
            return
        self.enabled=True
        print('Checking assets in the previous installation...',flush=True)
        def match(item):
            name,r=item
            try:
                f=child(self.root,name)
                if f.is_file() and f.stat().st_size==r['size'] and sha(f)==r['sha256']:return name
            except (OSError,ValueError):pass
        with ThreadPoolExecutor(3) as pool:
            self.matches={n for n in pool.map(match,self.inventory.items()) if n}
        print(f'{len(self.matches)} of {len(self.inventory)} generated files match this release.',flush=True)
    def reuse(self,names,baseline=False):
        if not all(n in self.matches for n in names):return False
        if baseline and not all(self.builder.expected[n]['sha256']==self.inventory[n]['sha256'] for n in names):return False
        temps=[]
        try:
            for n in names:
                src=self.child(self.root,n)
                dest=self.child(self.builder.output,n)
                temp=self.builder.new('cache')
                temps.append((temp,dest))
                with src.open('rb') as f,temp.open('xb') as out:shutil.copyfileobj(f,out,1024*1024)
                if self.sha(temp)!=self.inventory[n]['sha256']:raise ValueError('Changed file')
        except (OSError,ValueError):
            for temp,_ in temps:temp.unlink(missing_ok=True)
            return False
        for temp,dest in temps:
            dest.parent.mkdir(parents=True,exist_ok=True)
            temp.replace(dest)
        if baseline:self.builder.published.update(names)
        return True
    def full(self):
        if self.matches!=set(self.inventory):return False
        # The complete build must verify before skipping reconstruction. Do not
        # silently keep partial outputs if a previous install is changed mid-copy.
        with ThreadPoolExecutor(3) as pool:
            for ok in pool.map(lambda n:self.reuse([n]),sorted(self.matches)):
                if not ok:raise RuntimeError('Source installation changed during update. Retry or leave the previous folder blank.')
        print('All generated files reused and verified. No conversion required.',flush=True)
        return True
