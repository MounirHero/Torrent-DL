# v7.8: frame pointer per backtrace leggibili nel crash_last.log
import io
p='/mnt/agents/work/bbr/ps5-homebrew-ui/tools/build.sh'
s=io.open(p,encoding='utf-8').read()
old='    args=("$standard" -O2 -Wall -Wextra -ffunction-sections -fdata-sections)\n'
assert s.count(old)==1
s=s.replace(old,'''    args=("$standard" -O2 -Wall -Wextra -ffunction-sections -fdata-sections)
    # v7.8: frame pointer = backtrace completi nel crash log (costo ~1%)
    args+=(-fno-omit-frame-pointer)
''')
io.open(p,'w',encoding='utf-8').write(s); print('ok')
