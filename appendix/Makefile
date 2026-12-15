# Makefile for artifact appendix

.PHONY: all renumber check clean

# Renumber claims C1..Cn (appendix order is the source of truth), then build.
all: renumber main.pdf

renumber:
	./renumber_claims.py

check:
	./renumber_claims.py --check

main.pdf: main.tex appendix.tex
	pdflatex main.tex
	pdflatex main.tex

clean:
	 rm -f *.aux *.log *.out main.pdf
