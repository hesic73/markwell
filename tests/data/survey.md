---
title: UI Survey 测试文档
tags: [editor, qt]
---

[TOC]

# Heading One 一级标题

This is a paragraph with **bold text**, *italic text*, ***bold italic***, ~~strike~~, ==highlight==, `inline code`, and a [link to example](https://example.com "Example title"). 中文段落混排 English words，测试**中文粗体**和*中文斜体*，以及标点符号：“引号”、《书名》。

Inline math: $E = mc^2$ and $\sum_{i=1}^{n} i = \frac{n(n+1)}{2}$ in a sentence. A footnote reference here[^1].

## Heading Two 二级标题

### Heading Three

#### Heading Four

##### Heading Five

###### Heading Six

## Lists

- Bullet item one
- Bullet item two 第二项
  - Nested item A
  - Nested item B
    - Deeper item
- Bullet item three

1. First ordered
2. Second ordered
   1. Nested ordered
   2. Another nested
3. Third ordered

- [ ] Task not done
- [x] Task done 已完成
- [ ] Another task

## Quote

> This is a blockquote. 这是引用。
> It spans two lines.
>
> > Nested quote.

## Code

```python
def hello(name: str) -> str:
    # greet someone
    return f"Hello, {name}!"
```

```
plain code block without language
```

## Math

$$
\int_0^\infty e^{-x^2}\,dx = \frac{\sqrt{\pi}}{2}
$$

## Table

| Name | Age | City 城市 |
| :--- | :-: | ---: |
| Alice | 30 | Beijing |
| Bob | 25 | New York |
| 张三 | 41 | 上海 |

## Image

![sample image](sample.png)

---

Last paragraph with a footnote[^2].

[^1]: First footnote text.
[^2]: Second footnote with **bold**.
