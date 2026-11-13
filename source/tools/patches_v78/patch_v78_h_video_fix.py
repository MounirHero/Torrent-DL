import io
p='/mnt/agents/work/bbr/ps5-homebrew-ui/src/psplay/video.hpp'
s=io.open(p,encoding='utf-8').read()
old='codec_v_.c_str(), codec_a_.c_str(), dur_, vw_log_, vh_log_);'
assert s.count(old)==1
s=s.replace(old,'codec_v_.c_str(), codec_a_.c_str(), dur_.load(), vw_log_, vh_log_);')
io.open(p,'w',encoding='utf-8').write(s); print('ok')
