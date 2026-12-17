"""Flash-Katalog: Sortierung, Formatargumente, Zeichensatz und Abdeckung."""
from pathlib import Path
import re,json
repo=Path(__file__).resolve().parents[1]
s=(repo/'firmware/main/language_texts.def').read_text()
rows=[tuple(json.loads('['+line[2:-1]+']')) for line in s.splitlines() if line.startswith('X(')]
assert rows and [d for d,e in rows]==sorted(set(d for d,e in rows))
fmt=re.compile(r'%(?!%)(?:[-+ #0]*\d*(?:\.\d+)?)?(?:hh|ll|h|l|j|z|t|L)?[diouxXfFeEgGaAcspn]')
for de,en in rows:
 assert de and en
 assert fmt.findall(de)==fmt.findall(en),(de,en)
for size in [14,20,28]:
 font=(repo/f'firmware/main/fonts/font_de_{size}.c').read_text()
 glyphs={int(x,16) for x in re.findall(r'/\* U\+([0-9A-F]+)',font)}
 for de,en in rows:
  for ch in en:
   if ch not in '\n\r\t':assert ord(ch) in glyphs,(size,ch,en)
html=(repo/'firmware/main/web/index.html').read_text()
m=re.search(r'const I18N_EN = (\{.*?\});\nlet uiLanguage',html,re.S)
web=json.loads(m[1])
from html.parser import HTMLParser
class UI(HTMLParser):
 def __init__(self):super().__init__();self.skip=0;self.missing=[]
 def handle_starttag(self,tag,attrs):
  if tag in ['script','style','code']:self.skip+=1
  for key,value in attrs:
   if key in ['placeholder','title'] and value and re.search('[äöüÄÖÜß]',value) and value not in web:self.missing.append(value)
 def handle_endtag(self,tag):
  if tag in ['script','style','code']:self.skip-=1
 def handle_data(self,data):
  value=' '.join(data.split())
  if not self.skip and re.search('[äöüÄÖÜß]',value) and value not in web:self.missing.append(value)
a=UI();a.feed(html);assert not a.missing,a.missing
print(f'OK: {len(rows)} sortierte Flash-Texte, printf-Argumente, echte Display-Glyphen; {len(web)} Webtexte und statische Umlaute abgedeckt')
