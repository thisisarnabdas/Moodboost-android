# ChatGuard Third-Party Notices

Copyright (C) 2026 Arnab Das.

ChatGuard is distributed under the GNU General Public License v3.0 or later (`GPL-3.0-or-later`).

## Runtime dependencies

- **Qt 6.12.0** (`Core`, `Qml`, `Quick`, `Test`) - LGPL-3.0-only / GPL-3.0-only (The Qt Company Ltd.)

## Model training data

The Stage 1 model (`assets/chatguard_stage1.bin`) is trained on synthetic examples plus the following external corpora. All retained external datasets use **Creative Commons Attribution 4.0 International (CC BY 4.0)**: https://creativecommons.org/licenses/by/4.0/

The datasets were modified for training: text was normalized with ChatGuard's normalizer, filtered to the categories noted below, deduplicated, and combined with synthetic training data. No raw dataset text is redistributed in this repository.

### Banglish Hate Speech Dataset

- Title: Banglish (Bengali in English letter) Hate Speech Dataset
- Authors: Tahbib Manzoor, Monjurul Sharker Omi, Arpan Das Abir, Md. Wahidur Rahman Araf, Tanvir Ahmed Abir, Faisal Bin Ashraf
- Publisher: Mendeley Data, BRAC University, 2022
- DOI: https://doi.org/10.17632/58sff5bdxd.1
- License: CC BY 4.0
- Used subset: Banglish comments labeled Hate = Yes in the Sexual, Slang, Appearance, and Others categories; all Hate = No comments. Normalized and deduplicated.

### BanglaHarassNet

- Title: BanglaHarassNet: A Multi-Platform Annotated Dataset for Online Harassment and Cyberbullying Detection in Bangladeshi Social Media
- Authors: Md Mijanur Rahman, Md. Maruful Islam, Sonjoy Babu Sumon, Md. Amdadul Islam, Md. Rafi Hossain
- Publisher: Mendeley Data, Southeast University, 2026
- DOI: https://doi.org/10.17632/cw6jrvxmhf.1
- License: CC BY 4.0
- Used subset: Bangla, Romanized, and English text from the Cyberbullying, Hate Speech, Sexual Harassment, and Trolling sheets plus Neutral; normalized and deduplicated.

### ToxLex_bn

- Title: ToxLex_bn: A Curated Dataset of Bangla Toxic Language Derived from Facebook Comment
- Author: Mamun Or Rashid
- Publisher: Mendeley Data, Jahangirnagar University, 2022
- DOI: https://doi.org/10.17632/9pz8ssmc49.2
- License: CC BY 4.0
- Used subset: Base toxic bigrams from the Sexist & Patriarchic bully, Misogynist bully, Vulgar, incivility & sarcasm, Moral Policing & Swear, Racism on Body, Gender & Color, and Name Trolling categories; normalized and deduplicated.

The synthetic seed corpus in `resources/ai/chat_moderation.json` is part of this GPL-3.0-or-later project.
