# Повношвидкісний кодек (VW) -- походження

Файли цієї теки (крім `config.h` і `NOTICE.md`) і `application/source/dsp/fxp.h` перенесено без змін у логіці з
RadioFoundry (core/mbe, core/fec, core/dsp), 25.12.2026. Ліцензії -- у заголовку кожного файлу:

- MIT, Copyright (c) 2026 The RadioFoundry Authors -- усі, крім одного;
- `imbe_dec.c` -- ISC, Copyright (C) 2010 mbelib Author, з доповненнями The RadioFoundry Authors (MIT).

Текст ліцензії MIT RadioFoundry:

    Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
    documentation files (the "Software"), to deal in the Software without restriction, including without limitation
    the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to
    permit persons to whom the Software is furnished to do so, subject to the following conditions:

    The above copyright notice and this permission notice shall be included in all copies or substantial portions of
    the Software.

    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO
    THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
    AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
    TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
    SOFTWARE.

Збирається лише з `ENABLE_YSF_VW=1` (у прошивці) або на хості (тести); інакше кожен `.c` порожній.
У прошивці код лежить за кодеком AMBE (секція `.sfr_test_text`, шаблон у лінкер-скрипті).
