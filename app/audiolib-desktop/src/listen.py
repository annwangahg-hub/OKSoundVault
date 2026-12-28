"""Optional offline CLAP worker. One JSON request on stdin, ranked row indices on stdout."""
import sys, json, sqlite3, os, pathlib, hashlib
os.environ["HF_HUB_OFFLINE"]="1"
import numpy as np
import soundfile as sf
import torch
from scipy.signal import resample_poly
from math import gcd
from transformers import ClapModel, ClapProcessor

def main():
    req=json.load(sys.stdin.buffer)
    root=pathlib.Path(os.environ["LOCALAPPDATA"])/"OKSoundVault"
    path=root/"clap-model"
    proc=ClapProcessor.from_pretrained(str(path), local_files_only=True)
    model=ClapModel.from_pretrained(str(path),local_files_only=True,use_safetensors=True).eval()
    stamp=str([(p.name,p.stat().st_size,p.stat().st_mtime_ns) for p in sorted(path.glob("*")) if p.is_file()])
    conn=sqlite3.connect(root/"listen.sqlite")
    conn.execute("CREATE TABLE IF NOT EXISTS audio(key TEXT PRIMARY KEY, vec BLOB NOT NULL)")
    target=proc.feature_extractor.sampling_rate
    with torch.inference_mode():
        text=proc(text=[req["text"]],padding=True,truncation=True,return_tensors="pt")
        results=[]
        for i,filename in enumerate(req["paths"]):
            try:
                st=os.stat(filename)
                key=hashlib.sha256(repr((stamp,filename,st.st_size,st.st_mtime_ns)).encode()).hexdigest()
                cached=conn.execute("SELECT vec FROM audio WHERE key=?",(key,)).fetchone()
                if cached:
                    vector=np.frombuffer(cached[0],dtype="<f4")
                else:
                    with sf.SoundFile(filename) as f:
                        rate=f.samplerate
                        if f.channels>32 or rate>384000 or not f.frames: continue
                        raw=f.read(10*rate,dtype="float32",always_2d=True).mean(axis=1)
                    if rate!=target:
                        g=gcd(target,rate)
                        raw=resample_poly(raw,target//g,rate//g)
                    features=proc.feature_extractor(raw,sampling_rate=target,return_tensors="pt")
                    out=model(**text,**features)
                    vector=out.audio_embeds[0].cpu().numpy().astype("<f4")
                    if not np.isfinite(vector).all():continue
                    conn.execute("INSERT OR REPLACE INTO audio VALUES(?,?)",(key,vector.tobytes()))
                    conn.commit()
                if "query" not in locals():
                    feat=proc.feature_extractor(np.zeros(target,dtype=np.float32),sampling_rate=target,return_tensors="pt")
                    query=model(**text,**feat).text_embeds[0].cpu().numpy()
                score=float(vector@query)
                if np.isfinite(score):results.append((i,score))
            except (OSError,ValueError,RuntimeError):
                continue
        print(json.dumps(sorted(results,key=lambda it:it[1],reverse=True)))
    conn.close()

if __name__=="__main__":main()
