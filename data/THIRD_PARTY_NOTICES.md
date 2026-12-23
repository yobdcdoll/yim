# Third-party data notices

YIM's runtime code is original. `data/base_dict.json` (482 hand-curated words) and
`data/base_dict.tsv` (346,706 generated entries covering all Chinese 1–6 character
words in the jieba dictionary) use the following open-source data sets. Only data
files were read, transformed (tone marks stripped, pinyin syllables validated,
weights derived from word frequency, output converted to YIM's TSV schema) and
redistributed; no third-party source code is compiled into or executed by YIM.

If YIM is distributed outside the team, review these notices and the derived
`base_dict.json` with whoever owns legal/licensing sign-off.

---

## 1. jieba / @node-rs/jieba word-frequency data

- Source: `jieba` dictionary (`dict.txt`) from <https://github.com/fxsjy/jieba>
  (MIT, Copyright (c) 2013 Sun Junyi), obtained via `@node-rs/jieba` 2.0.4
  (<https://github.com/napi-rs/node-rs>, MIT, Copyright (c) 2020-present LongYinan).
- Used for: the complete Chinese word list (1–6 characters) and frequency data used
  to generate `data/base_dict.tsv`; each word's weight is derived monotonically from
  its jieba frequency (480–950 range), not copied from the original counts.
- License (MIT):

```
MIT License

Copyright (c) 2013 Sun Junyi
Copyright (c) 2020-present LongYinan

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

---

## 2. pypinyin phrase and character pinyin data

- Source: `pypinyin` 0.56.0, `pypinyin/phrases_dict.json` and
  `pypinyin/pinyin_dict.json` from <https://github.com/mozillazg/python-pinyin>
  (MIT, Copyright (c) 2016 mozillazg, 闲耘).
- Used for: converting generated dictionary words to toneless pinyin, including
  phrase-level overrides for polyphonic characters.
- License (MIT):

```
The MIT License (MIT)

Copyright (c) 2016 mozillazg, 闲耘

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is furnished
to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS
FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER
IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
```

---

## 3. pinyin-pro polyphonic common-word pinyin data

- Source: `pinyin-pro` 3.29.5, `dict2`–`dict5` word→pinyin maps from
  <https://github.com/zh-lx/pinyin-pro> (MIT, Copyright (c) 2022-present zh-lx).
- Used for: additional phrase-level pinyin overrides (e.g. 银行, 音乐, 喜欢).
- License (MIT):

```
MIT License

Copyright (c) 2022-present zh-lx

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```
