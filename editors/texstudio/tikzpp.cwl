# tikzpp package: TikZ++ fast vector graphics (LuaLaTeX)
# Copy this file to TeXstudio's user completion folder:
#   Windows: %APPDATA%\texstudio\completion\user\     Linux: ~/.config/texstudio/completion/user/
# then restart TeXstudio. It loads when the document says \usepackage{tikzpp}.
#
#keyvals:\begin{tikzpp}#c
alt={%<description%>}
steps=%<overlays%>
baseline=%<fraction%>
nocache
#endkeyvals
#
#keyvals:\usepackage/tikzpp#c
default
compact
uncompressed
nocache
noforms
exe
stats
cachedir=%<folder%>
#endkeyvals
#
\begin{tikzpp}
\begin{tikzpp}[%<options%>]
\end{tikzpp}
\tikzppset{%<name=value, ...%>}
\tppset{%<name=value, ...%>}
\fdset{%<name=value, ...%>}#S
\tikzppfile{%<file.fd%>}
\tikzppfile[%<options%>]{%<file.fd%>}
\tikzppsteps{%<n%>}
\tikzppinfo
\tikzppclearcache
#
#keyvals:\begin{tikzpp}
baseline=%<cm%>
#endkeyvals
