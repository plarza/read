import subprocess
W,H,F=30,66,20
raw=subprocess.run(['ffmpeg','-v','error','-i','all.mov','-vf',f'fps={F},scale={W}:{H}','-pix_fmt','rgb24','-f','rawvideo','-'],capture_output=True).stdout
n=len(raw)//(W*H*3)
def kb(i):                                                      # the keyboard's own grey, at its foot
    o=(i*H*W+(H-2)*W+W//2)*3; r,g,b=raw[o:o+3]; return 205<r<235 and b-r>=2
up=[kb(i) for i in range(n)]; spans=[]; i=0
while i<n:
    if up[i]:
        j=i
        while j<n and up[j]: j+=1
        if j-i>4*F: spans.append((i/F,j/F))
        i=j
    i+=1
print(round(n/F,1),spans)
for name,(u,v) in zip(['letter','bug','snake'],spans[-3:]):
    a,b,c,d=u-1.4,u+1.6,v-1.9,v+3.0
    f=(f"[0:v]fps=60,split=4[w][x][y][z];[w]trim={a:.3f}:{u+.8:.3f},setpts=PTS-STARTPTS[o0];[x]trim={u+.8:.3f}:{b:.3f},setpts=(PTS-STARTPTS)/2.5[o1];[y]trim={b:.3f}:{c:.3f},setpts=(PTS-STARTPTS)/2.5[o2];[z]trim={c:.3f}:{d:.3f},setpts=PTS-STARTPTS[o3];[o0][o1][o2][o3]concat=n=4:v=1,fps=60,scale=804:-2[o]")
    subprocess.run(['ffmpeg','-v','error','-y','-i','all.mov','-filter_complex',f,'-map','[o]','-c:v','libx264','-crf','18','-pix_fmt','yuv420p','-movflags','+faststart',f'{name}.mp4'],check=True)
