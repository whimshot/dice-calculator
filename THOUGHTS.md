# Thoughts On A Dice Role Calculator

- [1. Dice Roll Nomenclature](#1-dice-roll-nomenclature)
  - [1.1. An Example](#11-an-example)
- [2. Problem Breakdown](#2-problem-breakdown)
  - [2.1. Questions](#21-questions)
    - [2.1.1. For The Dice Roller](#211-for-the-dice-roller)
    - [2.1.2. For The Equation Handler](#212-for-the-equation-handler)
- [3. Useful Libraries](#3-useful-libraries)
  - [3.1. Use *tiny-regex-c* To Capture Dice Roll Definitions](#31-use-tiny-regex-c-to-capture-dice-roll-definitions)
  - [3.2. Use *tinyexpr* To Handle Equations](#32-use-tinyexpr-to-handle-equations)

## 1. Dice Roll Nomenclature

### 1.1. An Example

A dice role comes in the form $3\text{d}4+5\text{d}8\text{kl}2+4$. This can be read as add these values together:

- $3\text{d}4$: roll a four sided die three times and sum the values.
- $5\text{d}8\text{kl}2$: roll an eight sided die five times and sum the two lowest values. $\text{kl}n$ is read as keep the lowest $n$ values, if $n$ is not specified then $n = 1$.
- $4$ (a constant)

Now add the three values together. So we get the following:

$$
\begin{aligned}
& 3\text{d}4+5\text{d}8\text{kl}2+4 {\xrightarrow{\text{roll}}} \\
& \text{D}4[1,3,2] + \text{D}8[7,7,7,3,8]\text{kl}2 + 4
\end{aligned}
$$
We take the sum of the values from the first roll and the sum of the two lowest values from the second roll and add the constant
$$
\begin{aligned}
&= (1 + 3 + 2) + (7 + 3) + 4 \\
&= 6 + 10 + 4 \\
&= 20
\end{aligned}
$$

## 2. Problem Breakdown

Starting with $3\text{d}4+5\text{d}8\text{kl}2+4$. We need to do the following:

- [ ] Capture the individual roll definitions like (i.e. $3\text{d}4$)
- [ ] Process each roll definitions (e.g $3\text{d}4 \xrightarrow{\text{roll}} \text{D}4[1,3,2] = 6$) and any constants.
- [ ] Build out the resulting equation $6 + 10 + 4$
- [ ] Process the resulting equation $6 + 10 + 4 = 20$

### 2.1. Questions

#### 2.1.1. For The Dice Roller

- [ ] What about an option to return $0 \ldotp\ldotp m-1$ for $\text{d}m$ instead of $1 \ldotp\ldotp m$?
- [ ] What about using the rolls to generate $n$-digit integers of base $m$
  $n\text{d}m \xrightarrow{\text{roll}} (\overline{a_1 a_2 \ldots a_{n-1} a_n})_m$
  where $a \in \mathbb{Z}_{\ge 0}$.  This would mean that rolls would return
  digits {$0 \ldotp\ldotp \text{sides}-1$} instead of {$1 \ldotp\ldotp \text{sides}$}?
  - $8\text{c (coin flips)} \xrightarrow{\text{roll}} (10010101)_2$
  - $5\text{d}4 \xrightarrow{\text{roll}} (10013)_4$
  - $8\text{d}12 \xrightarrow{\text{roll}} (064B7570)_{12}$ or $(64B7570)_{12}$
    as leadding $0$s would be ignored for the resulting integer.

#### 2.1.2. For The Equation Handler

- [ ] What about including more than just the typical addition and subtraction between rolls?
  - [ ] Multiplication ${3\text{d}4} \times {5\text{d}8\text{kl}2}$
  - [ ] Division ${3\text{d}4} \div {5\text{d}8\text{kl}2}$ or $\frac{3\text{d}4}{5\text{d}8\text{kl}2}$
  - [ ] Exponents ${3\text{d}4}^{5\text{d}8\text{kl}2}$


## 3. Useful Libraries

### 3.1. Use *tiny-regex-c* To Capture Dice Roll Definitions

[tiny-regex-c](https://github.com/kokke/tiny-regex-c)

### 3.2. Use *tinyexpr* To Handle Equations

[tinyexpr](https://github.com/codeplea/tinyexpr)
