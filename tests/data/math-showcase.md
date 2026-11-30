# Math

A short display equation, then a `multline` that spans the column: the first
line starts at the left and the last ends at the right.

$$
\int_0^\infty e^{-x^2}\,dx = \frac{\sqrt{\pi}}{2}
$$

$$
\begin{multline}
a + b + c \\
+ d + e + f + g \\
+ h + i = 0
\end{multline}
$$

A commutative diagram and a `cases*` row whose condition is text with math inside it.

$$
\begin{CD}
A @>f>> B \\
@VgVV @VVhV \\
C @>>k> D
\end{CD}
$$

$$
\begin{cases*}
1 & if $x$ is odd \\
0 & otherwise
\end{cases*}
$$

$$
\text{if $x>0$ then $y=\frac{1}{x}$}
\qquad \ketbra{\psi}{\phi}
\qquad \splitfrac{a+b+c}{+d+e}
\qquad \cancel{x+y}
$$

$$
\adjustlimits\lim_{n\to\infty}\sup_{p\ge n} a_p
$$
