# SPDX-License-Identifier: GPL-3.0-or-later
"""Authored synthetic vocabularies for the English gate (slice A).

Everything in this file was written for Moodboost (no third-party corpus):
short conversational templates + slot vocabularies per language, used by
tools/train_english_gate.py with a fixed seed to generate training and
held-out sentences. Romanized languages (Banglish, Hinglish, Roman Urdu,
Arabizi, Pinyin, Romaji) have no permissively licensed chat corpus we
could bundle, so seeded synthetic generation is used and documented as
such in README.md. Held-out hand-written sentences at the bottom are
never used for training.
"""

# ---------------------------------------------------------------------------
# Shared gate constants (mirror EnglishGate.cpp; keep in sync)
# ---------------------------------------------------------------------------

# Non-ASCII Latin loanwords accepted after diacritic folding (L1 allowlist).
LOANWORDS = [
    "cafe", "resume", "naive", "facade", "fiance", "fiancee", "cliche",
    "pinata", "jalapeno", "creme", "brulee", "souffle", "touche",
    "protege", "expose", "communique", "detente", "voila", "deja",
    "pate", "risque", "divorcee", "nee", "tete",
]

# Obscure two-letter ESDB entries dropped from the dictionary asset:
# they collide with romanized function words in many languages and are
# not everyday English.
DROP_TWO_LETTER = (
    "ki na ar er ta te ke je ei oi da ka ma pa ya za ba ha ho jo la le lo "
    "mi mo mu ne nu pe pi qi re si ti un ut xi xu"
).split()

# Dictionary curation exclusions: foreign greetings ESDB lists as
# loanwords. The companion gate must reject them standalone, so they are
# removed from the dictionary asset at build time (this is dictionary
# curation, not a runtime marker/block list).
DICTIONARY_EXCLUSIONS = [
    "hola", "bonjour", "ciao", "merci", "adios", "gracias", "danke",
    "namaste", "sayonara", "konnichiwa", "arigato", "kamusta", "habibi",
    "bujhtesina", "kmn", "aso", "kabar",
]

# Chat abbreviations / informal forms added to the dictionary asset
# (contractions are generated in the training script).
CHAT_WORDS = (
    "lol lmao rofl haha hahaha hehe omg btw idk tbh imo imho fyi asap "
    "brb gtg ttyl thx pls plz u ur urs ya yep yeah nope nah gonna wanna "
    "gotta kinda sorta dunno gimme lemme cuz coz cos thru tho til till "
    "yea ok okay alright wow yay hmm huh meh phew oops ouch aww bro sis "
    "dude guys mate folks fam bestie crush vibe vibes mood moody chill "
    "relaxing stressed stressing overthinking sleepless tiredness "
    "selfcare mindfulness journaling gratitude affirmations breathing "
    "meditation meditate meditating yoga workout workouts gym selfie "
    "phone phones laptop laptops wifi internet online offline app apps "
    "chat chats chatting texting texts email emails video videos photo "
    "photos music songs movie movies game games gaming stream streams "
    "coffee tea breakfast lunch dinner snack snacks water walk walks "
    "walking running jogging cycling swimming reading writing drawing "
    "singing dancing cooking baking gardening shopping studying working "
    "sleeping dreaming waking resting napping yawning crying laughing "
    "smiling worrying hoping wishing praying coping healing growing "
    "learning trying failing winning losing hurting aching shaking "
    "trembling sweating blushing stammering panicking freaking venting "
    "ranting sobbing weeping sighing groaning moaning screaming shouting "
    "whispering mumbling stuttering hiccuping sneezing coughing "
    "anyways anyway whatever whenever wherever whoever whomever "
    "something anything nothing everything someone anyone everyone "
    "nobody somebody everybody somewhere anywhere everywhere nowhere "
    "sometimes always never often rarely usually frequently occasionally "
    "recently lately currently previously finally eventually suddenly "
    "gradually slowly quickly quietly loudly softly gently roughly "
    "happily sadly angrily calmly nervously anxiously peacefully "
    "thankyou goodnight goodmorning welcomeback takecare seeyou "
    "missyou loveyou hateyou needyou wantyou helpme tellme showme "
    "giveme letme lets cant dont wont didnt doesnt isnt arent wasnt "
    "werent havent hasnt hadnt couldnt wouldnt shouldnt im ive ill id "
    "youre youve youll youd hes shes its were weve well wed theyre "
    "theyve theyll theyd thats whats heres theres lets aint gonna "
    "wanna gotta kinda sorta lotta dunno yeah yep yup nope nah "
    "kinda sorta kinda hmm mhm uhuh aha ooh aah eh um uh er "
    "monday tuesday wednesday thursday friday saturday sunday "
    "january february march april may june july august september "
    "october november december"
).split()

# Foreign proper nouns that appear inside otherwise-English sentences
# (positive training: a place/person name must not flip the gate).
PROPER_NOUNS = [
    "Dhaka", "Ashuganj", "Chattogram", "Khulna", "Rajshahi", "Sylhet",
    "Barisal", "Cumilla", "Narayanganj", "Gazipur", "Mymensingh",
    "Rangpur", "Cox's Bazar", "Brahmanbaria", "Kishoreganj", "Tangail",
    "Ami", "Arif", "Fatima", "Rahim", "Karim", "Nasrin", "Tanvir",
    "Shakib", "Tamim", "Priya", "Rahul", "Ananya", "Vikram", "Sneha",
    "Ahmed", "Mohammed", "Ayesha", "Yusuf", "Mariam", "Hassan", "Layla",
    "Omar", "Zainab", "Kenji", "Yuki", "Hiroshi", "Sakura", "Wei",
    "Xiaoming", "Li Na", "Zhang Wei", "Mei Ling", "Jian", "Fang",
    "Sofia", "Mateo", "Valentina", "Lukas", "Emma", "Hans", "Greta",
    "Pierre", "Marie", "Camille", "Louis", "Budi", "Siti", "Agus",
    "Dewi", "Jose", "Maria", "Juan", "Ana", "Rosa", "Carlos",
]

# ---------------------------------------------------------------------------
# English synthetic chat (positives)
# ---------------------------------------------------------------------------

EN_FEELINGS = (
    "anxious sad happy tired stressed calm angry lonely overwhelmed "
    "nervous excited bored grateful hopeful hopeless restless peaceful "
    "irritated frustrated depressed cheerful gloomy relaxed tense "
    "worried scared confident shy proud ashamed guilty jealous "
    "homesick sleepless exhausted energetic motivated lazy focused "
    "distracted confused relieved content miserable joyful furious "
    "annoyed delighted uneasy comfortable uncomfortable numb empty "
    "broken lost stuck trapped free alive awake sleepy hungry thirsty"
).split()

EN_ACTIVITIES = (
    "walking running reading writing cooking drawing singing dancing "
    "studying working sleeping meditating journaling exercising "
    "gardening shopping cleaning praying breathing stretching "
    "swimming cycling hiking fishing painting knitting coding gaming "
    "chatting texting calling visiting travelling driving waiting "
    "thinking dreaming planning resting napping yawning crying "
    "laughing smiling worrying hoping wishing coping healing"
).split()

EN_THINGS = (
    "sleep work school family friends money health weather music "
    "food coffee tea water exercise meditation journal gratitude "
    "breathing morning evening night weekend holiday exam interview "
    "meeting deadline project phone laptop book movie song game "
    "garden park river beach mountain city village home room bed "
    "window rain sunshine wind clouds stars moon sun sky earth "
    "heart mind body soul brain stomach headache backache toothache "
    "fever cough cold flu pain ache cramp bruise wound scar"
).split()

EN_TEMPLATES = [
    "i feel {f} today", "i am feeling {f} right now",
    "i feel so {f} these days", "why do i feel {f} all the time",
    "i have been feeling {f} lately", "feeling {f} and i don't know why",
    "i'm {f} today please help me", "i feel {f} can you help me",
    "help me i feel {f}", "please help me calm down i feel {f}",
    "i can't sleep because i feel {f}", "i couldn't sleep last night",
    "i slept badly last night and feel {f}", "how can i sleep better",
    "give me some sleep tips please", "i need tips to sleep well",
    "what should i do when i feel {f}", "how do i stop feeling {f}",
    "i want to feel calm and {f}", "today was a good day i feel {f}",
    "i went for a walk and feel {f}", "i tried {a} and it helped",
    "{a} helps me when i feel {f}", "i love {a} in the morning",
    "i have been {a} every day this week", "should i try {a} today",
    "i am thinking about {t} a lot", "i worry about {t} every night",
    "my {t} is making me feel {f}", "i need advice about {t}",
    "can we talk about {t}", "tell me something about {t}",
    "what is the weather like today", "how is the weather in {p}",
    "i visited {p} last week", "i live in {p} with my family",
    "my friend {p} ate a mango at noon", "i met {p} yesterday evening",
    "{p} is a nice place to visit", "i want to travel to {p} someday",
    "thank you so much for listening", "thanks for being here for me",
    "you always make me feel better", "i really appreciate your help",
    "good morning how are you today", "good night sleep well everyone",
    "hello how are you feeling today", "hi there i need some advice",
    "hey can i talk to you for a minute", "i just need someone to listen",
    "nobody understands how i feel", "i feel like nobody cares about me",
    "my family doesn't understand me", "my friends are busy all the time",
    "i miss my family very much", "i miss home so much these days",
    "work has been really stressful lately", "school is stressing me out",
    "i have an exam tomorrow and i feel {f}",
    "i am nervous about my interview", "the deadline is making me {f}",
    "i can't focus on my studies today", "i keep overthinking everything",
    "my mind won't stop racing at night", "i keep thinking about the past",
    "i want to start a new habit", "how can i build a morning routine",
    "give me a gratitude exercise please", "i am grateful for my family",
    "today i am thankful for {t}", "write me a positive affirmation",
    "i need some motivation today", "how do i stay motivated every day",
    "i feel {f} but i will keep trying", "small steps every day right",
    "i drank some water and went outside", "fresh air makes me feel {f}",
    "i listened to music and felt {f}", "music always calms me down",
    "i read a book before bed last night", "reading helps me relax",
    "can you suggest a breathing exercise", "teach me how to meditate",
    "i want to learn mindfulness please", "breathing slowly helps me",
    "inhale slowly and exhale gently", "i counted my breaths and calmed down",
    "what can i do to relax tonight", "i need a break from everything",
    "everything feels too much right now", "one thing at a time please",
    "i am proud of myself today", "i did something brave today",
    "i finished my work early today", "i cooked a nice meal for dinner",
    "the food was delicious tonight", "i had coffee with my friend",
    "we laughed a lot together today", "it was nice talking to you",
    "see you tomorrow take care", "please take care of yourself too",
    "i hope tomorrow is a better day", "tomorrow will be better i hope",
    "i believe things will get better", "this feeling will pass soon",
    "i am stronger than i think", "i can handle this one step at a time",
    "do you have any tips for {t}", "how can i improve my {t}",
    "my {t} hurts since yesterday", "i have a headache since morning",
    "my back hurts from sitting all day", "i need to stretch my body",
    "exercise makes me feel {f}", "i walked ten thousand steps today",
    "the rain makes me feel {f}", "sunshine always cheers me up",
    "i love watching the sunset", "the stars look beautiful tonight",
    "i woke up early this morning", "i overslept and missed my class",
    "i am running late for work", "traffic was terrible this morning",
    "my phone battery died last night", "my laptop is very slow today",
    "the internet is not working here", "can you help me with this app",
    "how does this app work exactly", "i like using this app every day",
    "this app helps me track my mood", "i logged my mood this morning",
    "my mood has been {f} this week", "tracking my mood helps me a lot",
    "i wrote in my journal today", "journaling clears my mind",
    "what should i write about today", "give me a journal prompt please",
    "i don't know what to say", "i have so much on my mind",
    "can i vent for a while", "i just want to cry today",
    "crying sometimes helps me feel better", "i laughed until i cried",
    "you made me smile thank you", "that was really kind of you",
    "i feel heard when i talk here", "thank you for understanding me",
    "is it normal to feel {f}", "everyone feels {f} sometimes right",
    "i thought i was the only one", "it helps knowing i am not alone",
    "we are in this together", "you are not alone in this",
    "please stay with me a while", "don't leave me alone tonight",
    "i am scared of being alone", "being alone makes me feel {f}",
    "i enjoy being alone sometimes", "solitude helps me recharge",
    "i need some quiet time today", "silence can be healing too",
]

EN_HELDOUT_TEMPLATES = [
    "honestly i have felt {f} since monday",
    "could you walk me through a calming routine",
    "my sleep schedule is completely messed up",
    "i keep waking up at three in the morning",
    "talking here always settles my thoughts",
    "i tried the breathing exercise and felt {f}",
    "what do people do when they feel {f} at work",
    "i am trying to be kinder to myself",
    "a short walk after dinner sounds lovely",
    "i finally cleaned my room and feel {f}",
]

# ---------------------------------------------------------------------------
# Romanized languages (negatives). Each entry: slot vocab + templates.
# Slots: {p}=pronoun/subject phrase, {f}=feeling, {v}=verb phrase,
# {n}=noun, {t}=time phrase, {q}=question word phrase.
# ---------------------------------------------------------------------------

ROMANIZED = {
    "banglish": {
        "p": "ami tumi apni se tara amra tomra amar tomar apnar tar tader amader".split(),
        "f": ("kharap bhalo valo klanto dukkhito chintito ekaki bhoye birokto "
              "ragannito hotash nirash asustho durbol shanto khushi anondito "
              "birokto osthir nissongo bishonno klanto ghum ghum").split(),
        "v": ("ghumate partechi na ghum asche na kanna pachche mon kharap lagche "
              "matha betha korche shorir kharap lagche kaj korte ichche korche na "
              "porashona korte parchi na khete ichche korche na baire jete chai "
              "bashay thakte chai bondhuder sathe kotha bolte chai ektu ghumate chai "
              "pani khete chai hatahati korte chai gan shunte chai boi porte chai").split(),
        "n": ("mon shorir matha ghum kaj porashona porikkha chakri taka poribar "
              "bondhu basha bari school college office rasta brishti rod "
              "sokal bikel raat dupur khabar cha coffee phone laptop").split(),
        "t": "ajke kalke ekhon tokhon sokale bikele raate dupure protidin majhe majhe".split(),
        "templates": [
            "amar mon kharap lagche", "ajke amar mon ta khub kharap",
            "ami khub klanto lagche ekhon", "amar ghum asche na raate",
            "tumi kemon acho ajke", "apni kemon achen ekhon",
            "ami bhalo achi dhonnobad", "amar matha betha korche khub",
            "ami kichu bujhte parchi na", "ki korbo bolo to ekhon",
            "amar kichui bhalo lagche na", "ekaki lagche khub ajke",
            "bondhura keu khobor ney na", "poribar ke khub miss kori",
            "kaj niye khub chintay achi", "porikkha niye bhoy pachchi",
            "ami ektu ghumate chai ekhon", "shorir ta khub durbol lagche",
            "kanna pachche amar khub", "mon ta shanto korte chai",
            "tumi ki amar sathe kotha bolba", "ektu kotha bolo amar sathe",
            "keu amake bujhe na ekhane", "ami khub chintito ajke",
            "kalke theke mon kharap amar", "raate ghum hoy na amar",
            "sokale uthte khub koshto hoy", "ami ar parchi na shotti",
            "ektu shahajjo koro amake please", "amar phone hang korse ekhon",
            "bashay jete ichche korche khub", "baire brishti hochche ekhon",
            "cha khete ichche korche amar", "khabar kheyechi dupure ami",
            "ami school e jabo kalke", "office e kaj onek ajke",
            "amar bondhu ajke ashe nai", "tara kothay geche bolo",
            "ami jani na ki hobe", "hobe hobe chinta koro na",
            "thik ache ami bujhlam ekhon", "na na ami thik achi",
            "khub bhalo laglo kotha bole", "dhonnobad tomake onek onek",
            "allah hafez bhalo theko", "assalamu alaikum kemon acho",
            "kmn aso tumi ajke", "ki khobor tomar bolo",
            "bujhtesina ki korbo ami", "matha kaj korche na amar",
            "amar {n} niye chinta hochche", "ami {t} khub {f}",
            "{p} {t} khub {f} lagche", "amar {n} ta khub kharap",
            "ami {v}", "{p} {v} {t}", "ajke {n} ta bhalo na",
            "amar {f} lagche {t}", "tumi {t} ki korba bolo",
        ],
        "heldout": [
            "amar mon ta ajke ekdom bhalo nai",
            "ghum theke uthe matha betha korche",
            "tumi ki ekhon bashay acho naki baire",
            "ami kalke gram e jabo poribarer sathe",
            "porashona niye khub tension hochche amar",
            "bondhu tumi kothay haraye gela bolo",
            "ajke saradin brishti porche baire",
            "amar khub khida lagche ekhon khabar dao",
            "se amake phone kore nai kalke theke",
            "ami ektu baire hatahati kore ashi",
        ],
    },
    "hinglish": {
        "p": "main tum aap woh hum mera meri mujhe tumhe aapko usko humko".split(),
        "f": ("udaas pareshan thaka hua akela khush gussa chintit bechain "
              "kamzor bimaar shant naraz khushnaseeb badnaseeb").split(),
        "v": ("so nahi pa raha hoon neend nahi aa rahi hai rona aa raha hai "
              "mann nahi lag raha hai kaam karna hai padhai karni hai "
              "ghar jana hai bahar jana hai khana khana hai chai peeni hai "
              "doston se baat karni hai aaram karna hai").split(),
        "n": ("mann dil dimaag neend kaam padhai pariksha naukri paisa parivaar "
              "dost ghar school college daftar sadak baarish dhoop subah "
              "shaam raat dopahar khana chai phone laptop").split(),
        "t": "aaj kal abhi tab subah shaam raat dopahar roz kabhi kabhi".split(),
        "templates": [
            "mujhe bahut udaas lag raha hai", "aaj mera mann bahut kharab hai",
            "main bahut thak gaya hoon aaj", "mujhe neend nahi aa rahi hai",
            "tum kaise ho aaj kal", "aap kaise hain abhi",
            "main theek hoon dhanyavaad aapko", "mere sar mein dard hai",
            "mujhe kuch samajh nahi aa raha", "kya karoon batao mujhe ab",
            "mujhe kuch accha nahi lag raha", "akela lag raha hai bahut",
            "dost koi khabar nahi leta", "parivaar ki bahut yaad aati hai",
            "kaam ko lekar bahut chinta hai", "pariksha se darr lag raha hai",
            "main thoda sona chahta hoon", "shareer bahut kamzor lag raha hai",
            "rona aa raha hai mujhe bahut", "mann ko shant karna hai",
            "kya tum mujhse baat karoge", "thodi baat karo mere saath",
            "koi mujhe samajhta nahi yahan", "main bahut pareshan hoon aaj",
            "kal se mann kharab hai mera", "raat ko neend nahi aati",
            "subah uthna bahut mushkil hai", "main aur nahi kar sakta",
            "thodi madad karo meri please", "mera phone hang ho gaya hai",
            "ghar jane ka mann kar raha hai", "bahar baarish ho rahi hai",
            "chai peene ka mann kar raha hai", "khana kha liya dopahar mein",
            "main school jaunga kal subah", "daftar mein kaam bahut hai",
            "mera dost aaj nahi aaya", "woh kahan gaya batao mujhe",
            "mujhe nahi pata kya hoga", "ho jayega chinta mat karo",
            "theek hai main samajh gaya", "nahi nahi main theek hoon",
            "bahut accha laga baat karke", "shukriya tumhara bahut bahut",
            "namaste aap kaise hain", "kya haal hai tumhara batao",
            "samajh nahi aa raha kya karoon", "dimaag kaam nahi kar raha",
            "mera {n} ko lekar chinta hai", "main {t} bahut {f} hoon",
            "{p} {t} bahut {f} hai", "mera {n} bahut kharab hai",
            "mujhe {v}", "{p} {v} {t}", "aaj {n} accha nahi hai",
        ],
        "heldout": [
            "aaj mera mann bilkul accha nahi hai",
            "neend se uthke sar dard ho raha hai",
            "tum abhi ghar par ho ya bahar",
            "main kal gaon jaunga parivaar ke saath",
            "padhai ko lekar bahut tension hai mujhe",
            "dost tum kahan kho gaye batao",
            "aaj saara din baarish ho rahi hai",
            "mujhe bahut bhookh lagi hai khana do",
            "usne mujhe kal se phone nahi kiya",
            "main thoda bahar tahal ke aata hoon",
        ],
    },
    "roman_urdu": {
        "p": "main tum aap woh hum mera meri mujhe tumhe aapko usay humen".split(),
        "f": ("udaas pareshan thaka hua akela khush naraz bechain kamzor "
              "bemaar pur sukoon ghamgeen mayoos").split(),
        "v": ("so nahi pa raha neend nahi aa rahi rona aa raha hai "
              "dil nahi lag raha kaam karna hai parhai karni hai ghar jana hai "
              "khana khana hai chai peeni hai doston se baat karni hai").split(),
        "n": ("dil dimaag neend kaam parhai imtihan naukri paisa khandan "
              "dost ghar school college daftar sarak barish dhoop subah "
              "shaam raat dopahar khana chai phone").split(),
        "t": "aaj kal abhi tab subah shaam raat dopahar roz kabhi kabhi".split(),
        "templates": [
            "mujhe bohat udaas lag raha hai", "aaj mera dil bohat kharab hai",
            "main bohat thak gaya hoon", "mujhe neend nahi aa rahi",
            "tum kaise ho aaj kal", "aap kaise hain abhi",
            "main theek hoon shukriya aapka", "mere sar mein dard hai bohat",
            "mujhe kuch samajh nahi aa raha", "kya karoon batao mujhe",
            "akela mehsoos kar raha hoon", "dost koi khabar nahi leta",
            "khandan ki bohat yaad aati hai", "kaam ki bohat fikar hai",
            "imtihan se darr lag raha hai", "main thoda sona chahta hoon",
            "jism bohat kamzor lag raha hai", "rona aa raha hai mujhe",
            "dil ko sukoon chahiye mujhe", "kya tum mujhse baat karoge",
            "koi mujhe samajhta nahi yahan", "main bohat pareshan hoon aaj",
            "raat ko neend nahi aati mujhe", "subah uthna bohat mushkil hai",
            "thodi madad karo meri baraye meharbani", "ghar jane ko dil kar raha hai",
            "bahar barish ho rahi hai", "chai peene ko dil kar raha hai",
            "khana kha liya hai maine", "mera dost aaj nahi aaya",
            "mujhe nahi maloom kya hoga", "ho jayega fikar na karo",
            "theek hai main samajh gaya", "bohat acha laga baat karke",
            "assalamu alaikum kaise ho", "kya haal hai tumhara batao",
            "mera {n} ki fikar hai mujhe", "main {t} bohat {f} hoon",
            "{p} {t} bohat {f} hai", "mujhe {v}",
        ],
        "heldout": [
            "aaj mera dil bilkul theek nahi hai",
            "tum abhi ghar par ho ya bahar ho",
            "main kal gaon jaunga khandan ke saath",
            "parhai ki bohat tension hai mujhe aaj",
            "aaj saara din barish hoti rahi hai",
            "mujhe bohat bhookh lagi hai abhi",
            "usne kal se mujhe phone nahi kiya",
            "main thoda bahar sair karke aata hoon",
        ],
    },
    "arabizi": {
        "p": "ana enta enti huwa hiya ihna ento huma anaaya".split(),
        "f": ("taaban zaalan khayef wahid mabsut hazin ghadban qalil "
              "marid daeef hadi metwattar").split(),
        "v": ("mish ader anam mish gayli nom ayez abki mish ader akammel "
              "ayez ashtaghal ayez azaker ayez aruh el beit ayez akol "
              "ayez ashrab shay ayez akallem ashabi").split(),
        "n": ("albi demaghi nom shoghl mazakra emtihan wazifa flous aila "
              "ashab beit madrasa gamaa maktab shareh matar shams sabah "
              "masa leil dohr akel shay telefon").split(),
        "t": "elnaharda bokra delwaati embareh elsobh elmasa elleil kol yom".split(),
        "templates": [
            "ana taaban awi elnaharda", "ana zaalan min kol haga",
            "mish ader anam elleil da", "enta ezayak elnaharda ya sahbi",
            "enti ezayek delwaati", "ana kowayes elhamdulillah shukran",
            "demaghi wagani awi elnaharda", "ana mish fahem haga khales",
            "aamel eh delwaati olly", "ana wahid awi elnaharda",
            "ashabi mahadesh bisal alaya", "wahshani ailt awi awi",
            "ana qalil min elshoghl", "khayef min elemtihan awi",
            "ana ayez anam shwaya", "gesmi daeef awi elnaharda",
            "ana ayez abki delwaati", "ayez ahdi nafsi shwaya",
            "enta momken tekallem maaya", "mahadesh biefhamni hena khales",
            "ana metwattar awi elnaharda", "mish banam elleil khales",
            "elsobh soob awi alaya", "saadni shwaya law samaht",
            "ana ayez aruh elbeit", "barra fi matar delwaati",
            "ayez ashrab shay delwaati", "ana akalt eldohr khalas",
            "sahbi magash elnaharda khales", "ana mish aref eh hayehsal",
            "khalas ana fehemt delwaati", "mabsut awi enna etkallamna",
            "sabah elkheir ezayak enta", "masa elkheir ya sahbi",
            "habibi enta ezayak elnaharda", "ya habibi wahshani awi",
            "ana {f} awi {t}", "ana {v}", "{p} {f} awi elnaharda",
            "ana qalil min {n}", "el{n} taabni awi",
        ],
        "heldout": [
            "ana elnaharda mish kowayes khales",
            "enta delwaati felbeit wala barra",
            "ana bokra haruh elbalad ma ailt",
            "elmazakra taabani awi elayam di",
            "elnaharda kollo matar barra",
            "ana gaaan awi delwaati ayez akol",
            "huwa makallemnish min embareh khales",
            "ana haruh atmasha shwaya barra",
        ],
    },
    "pinyin": {
        "p": "wo ni ta women nimen tamen wode nide tade".split(),
        "f": ("leinan shangxin gaoxing jiaolv gudan shengqi haipa "
              "pibei kaixin nanguo jinzhang fangxin").split(),
        "v": ("shuibuzhao xiangku buxiang gongzuo xiang xuexi xiang huijia "
              "xiang chifan xiang he cha xiang he pengyou liaotian "
              "xiang xiuxi yixia").split(),
        "n": ("xin naodai shuimian gongzuo xuexi kaoshi gongzuo qian jiaren "
              "pengyou jia xuexiao daxue bangongshi malu yu taiyang zaoshang "
              "wanshang yewan zhongwu fan cha shouji").split(),
        "t": "jintian mingtian xianzai zuotian zaoshang wanshang yewan meitian".split(),
        "templates": [
            "wo jintian hen nanguo", "wo xianzai hen lei hen lei",
            "wo wanshang shuibuzhao jiao", "ni jintian zenmeyang a",
            "ni xianzai haoma pengyou", "wo hen hao xiexie ni",
            "wo de tou hen teng", "wo shenme dou bu dong",
            "wo yinggai zenme ban ne", "wo jintian hen gudan",
            "pengyou dou bu lianxi wo", "wo hen xiang wo de jiaren",
            "wo danxin wo de gongzuo", "wo haipa mingtian de kaoshi",
            "wo xiang shui yihuir", "wo de shenti hen xu",
            "wo xiang ku yichang", "wo xiang rang ziji anjing xialai",
            "ni keyi he wo liaotian ma", "meiyou ren dong wo de xinqing",
            "wo jintian hen jiaolv", "wo yewan zongshi shuibuzhao",
            "zaoshang qichuang tai nan le", "qing bangbang wo haoma",
            "wo xiang hui jia le", "waimian xianzai xia yu le",
            "wo xiang he yi bei cha", "wo zhongwu chi le fan",
            "wo de pengyou jintian mei lai", "wo bu zhidao hui zenmeyang",
            "hao de wo mingbai le", "he ni liaotian hen kaixin",
            "zaoshang hao ni chi le ma", "wanshang hao zao dian xiuxi",
            "xiexie ni de bangzhu", "dui bu qi wo lai wan le",
            "wo {t} hen {f}", "wo {v}", "{p} jintian hen {f}",
            "wo danxin wo de {n}",
        ],
        "heldout": [
            "wo jintian de xinqing bu tai hao",
            "ni xianzai zai jia haishi zai waibian",
            "wo mingtian yao hui laojia kan jiaren",
            "xuexi de yali tai da le jintian",
            "jintian yizhi xia yu meiyou ting",
            "wo xianzai hen e xiang chifan",
            "ta zuotian meiyou gei wo da dianhua",
            "wo xiang qu waibian zou yi zou",
        ],
    },
    "romaji": {
        "p": "watashi anata kare kanojo watashitachi karera boku kimi".split(),
        "f": ("tsukareta kanashii ureshii fuan sabishii okotta kowai "
              "nemui genki byouki ochitsuita").split(),
        "v": ("nemurenai nakitai hatarakitakunai benkyou shitai ie ni kaeritai "
              "gohan wo tabetai ocha wo nomitai tomodachi to hanashitai "
              "yasumitai").split(),
        "n": ("kokoro atama suimin shigoto benkyou shiken shigoto okane kazoku "
              "tomodachi ie gakkou daigaku jimusho michi ame taiyou asa "
              "yoru yoru hiru gohan ocha denwa").split(),
        "t": "kyou ashita ima kinou asa yoru hiru mainichi".split(),
        "templates": [
            "watashi wa kyou kanashii desu", "watashi wa totemo tsukaremashita",
            "yoru nemurenakute komatte imasu", "anata wa kyou genki desu ka",
            "ima choushi wa dou desu ka", "watashi wa genki desu arigatou",
            "atama ga itai desu kyou", "watashi wa nani mo wakaranai",
            "dou sureba ii desu ka", "kyou wa totemo sabishii desu",
            "tomodachi ga renraku shite kurenai", "kazoku ni aitai desu",
            "shigoto no koto ga shinpai desu", "ashita no shiken ga kowai",
            "sukoshi nemuritai desu ima", "karada ga totemo darui desu",
            "nakitai kibun desu kyou", "kokoro wo ochitsuketai desu",
            "watashi to hanashite kuremasu ka", "dare mo watashi wo wakaranai",
            "kyou wa totemo fuan desu", "yoru zenzen nemurenai desu",
            "asa okiru no ga tsurai", "tasukete kudasai onegai shimasu",
            "ie ni kaeritai desu ima", "soto wa ame ga futte imasu",
            "ocha wo nomitai desu", "hiru gohan wo tabemashita",
            "tomodachi wa kyou kimasen deshita", "dou naru ka wakaranai",
            "hai wakarimashita arigatou", "hanashite tanoshikatta desu",
            "ohayou gozaimasu genki desu ka", "konbanwa yoku nemuremasu you ni",
            "arigatou gozaimasu tasukarimashita", "sumimasen okurete shimaimashita",
            "watashi wa {t} {f} desu", "watashi wa {v}",
            "{p} wa kyou {f} desu", "{n} no koto ga shinpai desu",
        ],
        "heldout": [
            "kyou wa kibun ga amari yokunai desu",
            "anata wa ima ie desu ka soto desu ka",
            "ashita kazoku ni ai ni kaerimasu",
            "benkyou no atsuryoku ga ookii desu",
            "kyou wa ichinichijuu ame deshita",
            "ima totemo onaka ga suite imasu",
            "kare wa kinou denwa shite kurenakatta",
            "soto wo sukoshi arukitai desu",
        ],
    },
}

# ---------------------------------------------------------------------------
# Hand-written held-out sentences (never trained on). Latin-script
# languages are written without diacritics, as typed on an English
# keyboard; the gate must still reject them.
# ---------------------------------------------------------------------------

HELDOUT_HAND = {
    "english": [
        "I have been feeling low since the weekend and nothing helps",
        "could you suggest a gentle routine for winding down tonight",
        "my thoughts keep racing whenever I try to fall asleep",
        "I finally went for a long walk and my head feels clearer",
        "talking to you makes the evenings feel less lonely",
        "I am proud that I finished my assignment despite feeling tired",
        "what can I do when anxiety shows up before a meeting",
        "I drank some water stretched a little and felt better",
        "my sister called me today and we laughed about old memories",
        "I want to build a small habit of journaling every night",
        "the weather in Sylhet is lovely this morning",
        "my friend Yusuf brought mangoes for everyone at lunch",
        "I visited my grandmother in the village last Friday",
        "please remind me to breathe slowly when I panic",
        "I slept through the whole night for once and feel rested",
        "sometimes I just need a quiet evening with a good book",
    ],
    "spanish": [
        "hoy me siento muy triste y no se porque",
        "no puedo dormir por la noche pensando en todo",
        "quiero hablar con alguien porque me siento solo",
        "gracias por escucharme siempre amigo",
        "manana tengo un examen y estoy nervioso",
        "mi familia vive lejos y la extrano mucho",
        "necesito descansar un poco esta tarde",
        "el trabajo me tiene muy estresado ultimamente",
        "quiero salir a caminar para despejar mi mente",
        "hoy llueve mucho y hace frio afuera",
    ],
    "french": [
        "je me sens tres triste aujourd hui sans raison",
        "je ne peux pas dormir la nuit je pense trop",
        "je veux parler avec quelqu un je me sens seul",
        "merci de toujours m ecouter mon ami",
        "demain j ai un examen et je suis nerveux",
        "ma famille habite loin et elle me manque",
        "je dois me reposer un peu cet apres midi",
        "le travail me stresse beaucoup ces jours ci",
        "je veux marcher pour me vider la tete",
        "il pleut beaucoup aujourd hui dehors",
    ],
    "german": [
        "ich fuhle mich heute sehr traurig ohne grund",
        "ich kann nachts nicht schlafen ich denke zu viel",
        "ich mochte mit jemandem sprechen ich fuhle mich allein",
        "danke dass du mir immer zuhorst mein freund",
        "morgen habe ich eine prufung und bin nervos",
        "meine familie wohnt weit weg und ich vermisse sie",
        "ich muss mich heute nachmittag etwas ausruhen",
        "die arbeit stresst mich in letzter zeit sehr",
        "ich mochte spazieren gehen um den kopf frei zu bekommen",
        "heute regnet es viel und es ist kalt draussen",
    ],
    "indonesian": [
        "hari ini saya merasa sangat sedih tanpa alasan",
        "saya tidak bisa tidur malam ini karena banyak pikiran",
        "saya ingin bicara dengan seseorang saya merasa kesepian",
        "terima kasih sudah selalu mendengarkan saya teman",
        "besok saya ada ujian dan saya gugup sekali",
        "keluarga saya tinggal jauh dan saya sangat rindu",
        "saya perlu istirahat sebentar sore ini",
        "pekerjaan membuat saya sangat stres akhir akhir ini",
        "saya ingin jalan jalan untuk menenangkan pikiran",
        "hari ini hujan deras dan dingin di luar",
        "apa kabar kamu hari ini teman",
        "saya sangat lelah dan ingin tidur sekarang",
    ],
    "tagalog": [
        "malungkot ako ngayon at hindi ko alam kung bakit",
        "hindi ako makatulog sa gabi kakaisip ng lahat",
        "gusto kong may makausap nalulungkot ako mag isa",
        "salamat sa palaging pakikinig sa akin kaibigan",
        "bukas may pagsusulit ako at kinakabahan ako",
        "malayo ang pamilya ko at miss na miss ko sila",
        "kailangan kong magpahinga ng kaunti ngayong hapon",
        "nakaka stress ang trabaho ko nitong mga nakaraan",
        "gusto kong maglakad lakad para luminaw ang isip ko",
        "umuulan ng malakas ngayon at malamig sa labas",
        "kamusta ka ngayon kaibigan ko",
        "pagod na pagod ako at gusto ko nang matulog",
    ],
    "portuguese": [
        "hoje me sinto muito triste sem motivo",
        "nao consigo dormir a noite pensando em tudo",
        "quero falar com alguem me sinto sozinho",
        "obrigado por sempre me ouvir amigo",
        "amanha tenho uma prova e estou nervoso",
        "minha familia mora longe e sinto muita saudade",
        "preciso descansar um pouco esta tarde",
        "o trabalho esta me estressando muito ultimamente",
    ],
    "italian": [
        "oggi mi sento molto triste senza motivo",
        "non riesco a dormire la notte pensando a tutto",
        "voglio parlare con qualcuno mi sento solo",
        "grazie per ascoltarmi sempre amico mio",
        "domani ho un esame e sono nervoso",
        "la mia famiglia vive lontano e mi manca molto",
        "devo riposare un poco questo pomeriggio",
        "il lavoro mi stressa molto ultimamente",
    ],
    "dutch": [
        "ik voel me vandaag erg verdrietig zonder reden",
        "ik kan s nachts niet slapen ik denk te veel",
        "ik wil met iemand praten ik voel me alleen",
        "bedankt dat je altijd naar me luistert vriend",
        "morgen heb ik een examen en ik ben zenuwachtig",
        "mijn familie woont ver weg en ik mis ze erg",
        "ik moet vanmiddag een beetje rusten",
        "het werk geeft me de laatste tijd veel stress",
    ],
    "turkish": [
        "bugun kendimi cok uzgun hissediyorum sebepsiz yere",
        "gece uyuyamiyorum her seyi dusunup duruyorum",
        "biriyle konusmak istiyorum kendimi yalniz hissediyorum",
        "her zaman beni dinledigin icin tesekkur ederim arkadasim",
        "yarin sinavim var ve cok gerginim",
        "ailem cok uzakta yasiyor ve onlari cok ozluyorum",
        "bugun ogleden sonra biraz dinlenmem gerekiyor",
        "is son zamanlarda beni cok strese sokuyor",
    ],
    "code_mixed": [
        "bro please help me amar phone hang korse",
        "please help me amar mon kharap lagche khub",
        "i am feeling kharap and ekaki today bro",
        "help me please mujhe bahut udaas lag raha hai",
        "bro i need help mera dil bahut kharab hai",
        "please tell me ki korbo ami ekhon bolo",
        "i feel sad aur akela lag raha hai mujhe",
        "my phone hang korse please help me bro",
        "ajke mon kharap but i need sleep tips",
        "ami khub klanto but i have work tomorrow",
        "gracias amigo but i feel sad today",
        "i am tired pero no puedo dormir esta noche",
        "merci beaucoup but i need help sleeping tonight",
        "ich bin mude and i cannot sleep tonight please help",
        "saya sangat lelah and i need to rest now",
        "kamusta kaibigan i feel sad today please help",
    ],
}
