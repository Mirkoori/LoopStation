# prova l'interfaccia con un finto plugin e salva uno screenshot
import pathlib
from playwright.sync_api import sync_playwright
r = pathlib.Path(__file__).parent
mock = """window.sent=[];window.ls={};window.__JUCE__={backend:{emitEvent:(n,d)=>sent.push(d.m),addEventListener:(n,f)=>ls[n]=f}};"""
with sync_playwright() as p:
    b = p.chromium.launch(); g = b.new_page(viewport={'width': 1180, 'height': 700}); errors = []
    g.on('pageerror', lambda e: errors.append(str(e)))
    g.add_init_script(mock); g.goto((r.parent / 'ui/index.html').as_uri())
    g.evaluate("""ls.meter({beat:2.3,bpm:120,level:.3,playing:true,host:true,tracks:[{s:3,p:.62,sec:8,undo:true},{s:4,p:.3,sec:4,undo:true},{s:2,p:.45,sec:0},{s:0,p:0,sec:0}]});
      const w=k=>Array.from({length:160},(_,i)=>Math.abs(Math.sin(i*k)*Math.sin(i*.13))*.9);ls.waves([w(.7),w(1.9),w(.4).slice(0,72).concat(Array(88).fill(0)),[]]);""")
    g.screenshot(path=str(r / 'ui.png'))
    g.click('[data-a="15"]'); g.click('#tracks section >> nth=0 >> [data-a="2"]'); g.click('[data-t="click"]'); g.click('#midi'); g.click('[data-a="5"]')
    print(g.evaluate('JSON.stringify(sent)'), errors); b.close()
