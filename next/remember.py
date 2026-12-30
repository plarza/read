"""What the prototype can be asked, for now by hand: next/remember.inc. Each: the book, what may be said of it, and words its passage begins at."""
import re, sys, zipfile, html, json
sys.path.insert(0, 'next')
T = {'pride': 'Pride and Prejudice', 'frankenstein': 'Frankenstein', 'alice': 'Alice’s Adventures in Wonderland', 'time': 'The Time Machine', 'metamorphosis': 'Metamorphosis', 'dorian': 'The Picture of Dorian Gray', 'sherlock': 'The Adventures of Sherlock Holmes'}
M = '''pride|she reads his letter realises wrong about him elizabeth lizzy darcy ashamed realizes misjudged prejudice truth wickham after|“How despicably have I acted
pride|he darcy proposes first time insults her family love rude proposal refuses rejected badly marry elizabeth declares|“In vain have I struggled
pride|mum mother mrs bennet nerves dad teases ill upset poor pretends complains husband jokes|You take delight in vexing me
pride|not pretty enough to dance with her darcy ball insult rude first meet overhears tolerable handsome ugly|“Which do you mean?” and turning round
pride|awful cousin mr collins proposes proposal won’t take no for answer refuses marry clergyman annoying|“I am not now to learn
pride|rude old lady catherine de bourgh turns up comes forbid marriage engagement argue garden aunt darcy confronts|“I will make no promise of the kind
pride|youngest sister lydia run ran off away wickham soldier officer elopes eloped news letter jane scandal|An express came at twelve last night
pride|friend charlotte lucas agrees marry boring collins security comfortable home money engaged surprised|“I see what you are feeling
pride|dad father mr bennet never see speak you again if marry him choose unhappy alternative collins funny|“An unhappy alternative is before you
pride|bump into each other big house pemberley surprise embarrassed blush meet darcy unexpectedly visits estate|They were within twenty yards of each other
pride|walks through mud muddy petticoat dirty judge sisters bingley walk netherfield jane sick ill|“Yes, and her petticoat
pride|lies letter tells jane hides what he she said doesn’t tell secret keeps part truth about|She dared not relate the other half
frankenstein|monster creature first opens eyes comes alive wakes born yellow experiment works victor night november made|It was on a dreary night of November
frankenstein|monster asks wants make female companion wife mate lonely woman bride demand another|I am alone and miserable
frankenstein|tears destroys rips up second female one he was making monster watches window angry|I trembled and my heart failed within me
frankenstein|justine servant girl maid blamed innocent little boy brother murder william trial confesses killed|“I did confess, but I confessed a lie
frankenstein|monster talks to blind old man cottage family friend kind alone de lacey|My heart beat quick; this was the hour
frankenstein|bride wife elizabeth killed murdered dead wedding night strangled body bed|She was there, lifeless and inanimate
frankenstein|sees own his reflection water pool ugly face monster himself horrified looks|I had admired the perfect forms
alice|cries so much nearly drowns swims tears pool crying salt water mouse|As she said these words her foot slipped
alice|cheshire cat disappears vanishes leaves only smile grin fades tail|“All right,” said the Cat
alice|baby turns into pig grunts duchess holding piglet|The baby grunted again
alice|playing croquet birds flamingos flamingoes mallets hedgehogs queen game balls|Alice thought she had never seen such a curious croquet-ground
alice|riddle no answer raven writing desk mad hatter tea party bird why|The Hatter opened his eyes very wide
alice|caterpillar asks who are you smoking hookah mushroom confused identity changed|The Caterpillar and Alice looked at each other
alice|painting white roses flowers red cards gardeners queen mistake scared|A large rose-tree stood near the entrance
time|machine stolen gone missing disappeared lost panic lawn sphinx can’t find|At once, like a lash across the face
time|saves rescues little woman weena from drowning river nobody helps|It happened that, as I was watching some of the little people
time|underground people morlocks eat eating others eloi cattle farm meat realises horror food|I felt pretty sure now that my second hypothesis
time|end of world earth beach giant crabs crab red sun dying future far cold|As I stared at this sinister apparition
time|puts flowers his pocket weena vase little pockets jacket|My pockets had always puzzled Weena
metamorphosis|wakes up woke bug insect beetle cockroach morning first beginning start gregor transformed|One morning, when Gregor Samsa woke
metamorphosis|father dad throws apples at him apple hurt back stuck angry|He had filled his pockets with fruit
metamorphosis|sister says get rid of it him grete enough monster can’t go on parents family|“Father, Mother”, said his sister
metamorphosis|furniture taken out room clings hangs picture wall lady fur mother faints|his attention was suddenly caught by the picture
metamorphosis|lodgers see him while plays violin sister music comes out room|His sister began to play; father
metamorphosis|dies dead died cleaner charwoman finds body end morning thin sad|“Come and 'ave a look at this
dorian|wishes wish painting portrait picture grow get old instead him soul young forever always deal|“How sad it is!” murmured Dorian Gray
dorian|actress sibyl vane performs acts terribly badly dumps her breaks up cruel leaves theatre juliet|“Yes,” he cried, “you have killed my love
dorian|notices picture painting portrait changed first time mouth cruel cruelty smile different|As he was turning the handle of the door, his eye fell
dorian|kills murders painter basil hallward stabs knife neck friend attic|Dorian Gray glanced at the picture, and suddenly an uncontrollable
dorian|stabs painting picture portrait end knife destroys dies ending old dead|He looked round and saw the knife that had stabbed Basil Hallward
dorian|brother james vane nearly shoots gun revenge too young face lamp light eighteen years|Set me under the lamp
dorian|blackmails scientist chemist alan campbell body get rid dispose letter forces|“I am so sorry for you, Alan
sherlock|woman outsmarts outsmarted beat beaten him irene adler photograph wins king bohemia clever|And that was how a great scandal threatened
sherlock|red haired headed man paid copy out encyclopaedia encyclopedia league job weird strange wilson|“‘Well, you have to be in the office
sherlock|snake comes down bell rope speckled band adder vent bed night doctor whistle roylott|“It is a swamp adder!” cried Holmes
sherlock|jewel gem diamond blue carbuncle found inside christmas goose bird crop wife stolen|See what my wife found in its crop!
sherlock|beggar turns out missing husband disguise washes face sponge neville st clair boone twisted lip|“Let me introduce you,” he shouted
sherlock|engineer loses lost thumb cut off hand doctor wound finger|He unwound the handkerchief and held out his hand
sherlock|stepfather disguised pretended fiance boyfriend typewriter hosmer angel fake money tricked|He conceives an idea more creditable
sherlock|nanny governess told cut off hair short dress blue copper beeches strange job|“‘Or to cut your hair quite short'''
def plain(s): return s.translate({0x2019: "'", 0x2018: "'", 0x201c: '"', 0x201d: '"', 0x2014: '-'}).lower()
text = {}
for b in T:
    z = zipfile.ZipFile(f'next/books/{b}.epub'); n = sum(x[0] == 'c' for x in z.namelist())
    text[b] = ' '.join(html.unescape(re.sub(r'<[^>]+>', '', p)) for i in range(n) for p in re.findall(r'<p>(.*?)</p>', z.read(f'c{i}.xhtml').decode()))
out, bad = [], 0
for l in M.split('\n'):
    b, words, key = l.split('|'); at = plain(text[b]).find(plain(key))
    if at < 0: print('not there:', b, key); bad += 1; continue
    end = at + 300; stops = [m.end() for m in re.finditer(r'[.!?][”’"\')]*(?= )', text[b][at:at + 420]) if m.end() > 150]
    end = at + (min(stops, key=lambda e: abs(e - 260)) if stops else 300)
    passage = text[b][at:end].strip()
    lead = ' '.join(re.findall(r"[\w'’\-]+", passage)[:9])
    out.append('{%s, %s, %s, %s},' % tuple(json.dumps(x, ensure_ascii=False) for x in (T[b], words, lead, passage)))
open('next/remember.inc', 'w').write('\n'.join(out) + '\n'); print(len(out), 'moments,', bad, 'missing')
