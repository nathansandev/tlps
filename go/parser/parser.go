package parser

import (
	"fmt"

	"github.com/nathansandev/tlps/go/lexer"
)

// Parser builds an error-tolerant CST from a lossless token stream.
//
// Recovery always consumes input or terminates. Missing expected tokens become
// zero-width synthetic leaves. Unexpected input is retained under KindError
// nodes and is never silently discarded.
type Parser struct {
	src    []byte
	tokens []lexer.Token
	pos    int

	diagnostics          []Diagnostic
	diagnosticLimit      int
	diagnosticsTruncated bool
	nodeCount             int
	nodeBudget            int
	stopped                bool
}

// Parse scans src and returns a complete CST. The tree always reconstructs
// src byte-for-byte from non-synthetic leaves, including malformed input.
func Parse(src []byte) *Tree {
	return ParseTokens(src, lexer.Scan(src))
}

// ParseString is Parse for a string source.
func ParseString(s string) *Tree {
	return Parse([]byte(s))
}

// ParseTokens builds a CST from an existing complete scanner stream over src.
// tokens must be the ordered lossless stream ending with KindEOF. The slice is
// retained by the tree; callers must not mutate it afterward.
func ParseTokens(src []byte, tokens []lexer.Token) *Tree {
	return parseTokensWithDiagnosticLimit(src, tokens, 0)
}

// ParseTokensWithDiagnosticLimit builds a CST while retaining at most the
// configured number of diagnostics plus one truncation record. A non-positive
// limit preserves the unbounded stage API behavior.
func ParseTokensWithDiagnosticLimit(src []byte, tokens []lexer.Token, maxDiagnostics int) *Tree {
	return parseTokensWithDiagnosticLimit(src, tokens, maxDiagnostics)
}

func parseTokensWithDiagnosticLimit(src []byte, tokens []lexer.Token, maxDiagnostics int) *Tree {
	if tokens == nil {
		tokens = lexer.Scan(src)
	}
	p := &Parser{
		src:              src,
		tokens:          tokens,
		diagnosticLimit: maxDiagnostics,
		nodeBudget:      nodeBudgetFor(src, tokens),
	}
	root := p.parseDocument()
	return &Tree{
		Root:        root,
		Source:      src,
		Tokens:      tokens,
		Diagnostics: p.diagnostics,
	}
}

func nodeBudgetFor(src []byte, tokens []lexer.Token) int {
	// Bound node creation by input size. Each token may expand into a small
	// constant number of interior nodes under recovery; keep headroom without
	// adding a second resource-limit category.
	n := len(tokens)*8 + len(src) + 64
	if n < 256 {
		n = 256
	}
	return n
}

func (p *Parser) parseDocument() *Node {
	doc := p.alloc(KindDocument)
	p.eatTrivia(doc)

	for !p.atEOF() && !p.stopped {
		if p.atDeclStart() {
			doc.Children = append(doc.Children, p.parseDeclaration())
			p.eatTrivia(doc)
			continue
		}
		before := p.pos
		errNode := p.recoverUntil(docSync, "expected declaration")
		if errNode != nil {
			doc.Children = append(doc.Children, errNode)
		}
		p.eatTrivia(doc)
		if p.pos == before && !p.atEOF() {
			doc.Children = append(doc.Children, p.takeError("unexpected token"))
			p.eatTrivia(doc)
		}
	}

	// Always drain remaining tokens so reconstruction stays byte-exact even
	// when the node budget stops structured parsing.
	p.drainRemaining(doc)
	doc.Span = spanOfChildren(doc.Children)
	return doc
}

// drainRemaining attaches every remaining scanner element as leaves under
// parent, including EOF. Leaf allocation here bypasses the structured-parse
// budget so source bytes are never dropped.
func (p *Parser) drainRemaining(parent *Node) {
	for p.pos < len(p.tokens) {
		tok := p.tokens[p.pos]
		if tok.Kind == lexer.KindEOF {
			parent.Children = append(parent.Children, p.takeEOF())
			return
		}
		if tok.Kind.IsTrivia() {
			parent.Children = append(parent.Children, p.leafTriviaForced())
			continue
		}
		parent.Children = append(parent.Children, p.leafTokenForced())
	}
}

func (p *Parser) parseDeclaration() *Node {
	switch p.peek() {
	case lexer.KindConst:
		return p.parseConstDecl()
	case lexer.KindStruct:
		return p.parseStructDecl()
	case lexer.KindType:
		return p.parseTypeDecl()
	case lexer.KindEnum:
		return p.parseEnumDecl()
	case lexer.KindDefault:
		return p.parseDefaultDecl()
	default:
		return p.recoverUntil(docSync, "expected declaration")
	}
}

func (p *Parser) parseConstDecl() *Node {
	n := p.alloc(KindConstDecl)
	p.expect(n, lexer.KindConst)
	p.eatTrivia(n)

	p.expectIdent(n, "const name")
	p.eatTrivia(n)

	if p.peek() == lexer.KindColon {
		p.expect(n, lexer.KindColon)
		p.eatTrivia(n)
		p.add(n, p.parseTypeExpr())
		p.eatTrivia(n)
	}

	p.expect(n, lexer.KindAssign)
	p.eatTrivia(n)

	p.add(n, p.parseValue())
	p.eatTrivia(n)

	p.optionalSemicolon(n)
	n.Span = spanOfChildren(n.Children)
	return n
}

func (p *Parser) parseStructDecl() *Node {
	n := p.alloc(KindStructDecl)
	p.expect(n, lexer.KindStruct)
	p.eatTrivia(n)

	p.expectIdent(n, "struct name")
	p.eatTrivia(n)

	p.expect(n, lexer.KindLBrace)
	p.eatTrivia(n)

	for !p.atEOF() && !p.stopped && p.peek() != lexer.KindRBrace {
		if p.peek() == lexer.KindIdent {
			p.add(n, p.parseStructField())
			p.eatTrivia(n)
			if p.peek() == lexer.KindSemicolon {
				p.expect(n, lexer.KindSemicolon)
				p.eatTrivia(n)
			}
			continue
		}
		if p.peek() == lexer.KindComma {
			p.add(n, p.takeError("comma is not a struct field separator"))
			p.eatTrivia(n)
			continue
		}
		before := p.pos
		errNode := p.recoverUntil(structBodySync, "expected struct field")
		if errNode != nil {
			p.add(n, errNode)
		}
		p.eatTrivia(n)
		if p.peek() == lexer.KindRBrace || p.atEOF() {
			break
		}
		if p.pos == before {
			p.add(n, p.takeError("unexpected token in struct body"))
			p.eatTrivia(n)
		}
	}

	p.expect(n, lexer.KindRBrace)
	p.eatTrivia(n)
	p.optionalSemicolon(n)
	n.Span = spanOfChildren(n.Children)
	return n
}

func (p *Parser) parseStructField() *Node {
	n := p.alloc(KindStructField)
	p.expectIdent(n, "field name")
	p.eatTrivia(n)

	switch p.peek() {
	case lexer.KindColon:
		p.expect(n, lexer.KindColon)
		p.eatTrivia(n)
		p.add(n, p.parseTypeExpr())
		p.eatTrivia(n)
		if p.peek() == lexer.KindAssign {
			p.expect(n, lexer.KindAssign)
			p.eatTrivia(n)
			p.add(n, p.parseValue())
			p.eatTrivia(n)
		}
	case lexer.KindAssign:
		p.expect(n, lexer.KindAssign)
		p.eatTrivia(n)
		p.add(n, p.parseValue())
		p.eatTrivia(n)
	default:
		p.add(n, p.missing(lexer.KindColon))
		p.note(p.curSpan(), "expected ':' or '=' in struct field")
	}
	n.Span = spanOfChildren(n.Children)
	return n
}

func (p *Parser) parseTypeDecl() *Node {
	n := p.alloc(KindTypeDecl)
	p.expect(n, lexer.KindType)
	p.eatTrivia(n)

	p.expectIdent(n, "type name")
	p.eatTrivia(n)

	p.expect(n, lexer.KindAssign)
	p.eatTrivia(n)

	p.add(n, p.parseTypeExpr())
	p.eatTrivia(n)

	p.optionalSemicolon(n)
	n.Span = spanOfChildren(n.Children)
	return n
}

func (p *Parser) parseEnumDecl() *Node {
	n := p.alloc(KindEnumDecl)
	p.expect(n, lexer.KindEnum)
	p.eatTrivia(n)

	p.expectIdent(n, "enum name")
	p.eatTrivia(n)

	p.expect(n, lexer.KindColon)
	p.eatTrivia(n)

	p.add(n, p.parseTypeExpr())
	p.eatTrivia(n)

	p.expect(n, lexer.KindLBrace)
	p.eatTrivia(n)

	for !p.atEOF() && !p.stopped && p.peek() != lexer.KindRBrace {
		if p.peek() == lexer.KindIdent {
			p.add(n, p.parseEnumMember())
			p.eatTrivia(n)
			switch p.peek() {
			case lexer.KindSemicolon:
				p.expect(n, lexer.KindSemicolon)
				p.eatTrivia(n)
			case lexer.KindComma:
				p.add(n, p.takeError("enum members require semicolon separators, not commas"))
				p.eatTrivia(n)
			}
			continue
		}
		if p.peek() == lexer.KindComma {
			p.add(n, p.takeError("enum members require semicolon separators, not commas"))
			p.eatTrivia(n)
			continue
		}
		before := p.pos
		errNode := p.recoverUntil(enumBodySync, "expected enum member")
		if errNode != nil {
			p.add(n, errNode)
		}
		p.eatTrivia(n)
		if p.peek() == lexer.KindRBrace || p.atEOF() {
			break
		}
		if p.pos == before {
			p.add(n, p.takeError("unexpected token in enum body"))
			p.eatTrivia(n)
		}
	}

	p.expect(n, lexer.KindRBrace)
	p.eatTrivia(n)
	p.optionalSemicolon(n)
	n.Span = spanOfChildren(n.Children)
	return n
}

func (p *Parser) parseEnumMember() *Node {
	n := p.alloc(KindEnumMember)
	p.expectIdent(n, "enum member name")
	p.eatTrivia(n)

	p.expect(n, lexer.KindAssign)
	p.eatTrivia(n)

	switch p.peek() {
	case lexer.KindString:
		lit := p.alloc(KindValueString)
		p.take(lit)
		lit.Span = spanOfChildren(lit.Children)
		p.add(n, lit)
	case lexer.KindNumber:
		lit := p.alloc(KindValueNumber)
		p.take(lit)
		lit.Span = spanOfChildren(lit.Children)
		p.add(n, lit)
	default:
		p.add(n, p.missing(lexer.KindString))
		p.note(p.curSpan(), "enum member requires a string or number literal")
		if !p.atEOF() && !enumBodySync(p.peek()) && p.peek() != lexer.KindIdent {
			p.add(n, p.takeError("unexpected enum member value"))
		}
	}
	p.eatTrivia(n)
	n.Span = spanOfChildren(n.Children)
	return n
}

func (p *Parser) parseDefaultDecl() *Node {
	n := p.alloc(KindDefaultDecl)
	p.expect(n, lexer.KindDefault)
	p.eatTrivia(n)

	p.expectIdent(n, "default name")
	p.eatTrivia(n)

	p.optionalSemicolon(n)
	n.Span = spanOfChildren(n.Children)
	return n
}

func (p *Parser) parseTypeExpr() *Node {
	n := p.alloc(KindTypeExpr)
	p.add(n, p.parseTypePrimary())
	p.eatTrivia(n)

	for p.peek() == lexer.KindPipe {
		p.expect(n, lexer.KindPipe)
		p.eatTrivia(n)
		p.add(n, p.parseTypePrimary())
		p.eatTrivia(n)
	}
	n.Span = spanOfChildren(n.Children)
	return n
}

func (p *Parser) parseTypePrimary() *Node {
	n := p.alloc(KindTypePrimary)
	kind := p.peek()

	if kind == lexer.KindIdent || kind == lexer.KindNull {
		// Look ahead: constructor if name is followed by '<'.
		if p.peekAhead(1) == lexer.KindLT {
			ctor := p.alloc(KindTypeConstructor)
			p.take(ctor) // constructor name (ident or null)
			p.eatTrivia(ctor)
			p.expect(ctor, lexer.KindLT)
			p.eatTrivia(ctor)

			if typeExprStart(p.peek()) {
				p.add(ctor, p.parseTypeExpr())
				p.eatTrivia(ctor)
			} else {
				p.add(ctor, p.missingTypeExpr())
			}

			for p.peek() == lexer.KindComma {
				p.expect(ctor, lexer.KindComma)
				p.eatTrivia(ctor)
				if p.peek() == lexer.KindGT {
					break
				}
				if typeExprStart(p.peek()) {
					p.add(ctor, p.parseTypeExpr())
					p.eatTrivia(ctor)
				} else {
					p.add(ctor, p.missingTypeExpr())
					break
				}
			}

			p.expect(ctor, lexer.KindGT)
			p.eatTrivia(ctor)
			ctor.Span = spanOfChildren(ctor.Children)
			p.add(n, ctor)
			n.Span = spanOfChildren(n.Children)
			return n
		}

		name := p.alloc(KindTypeName)
		p.take(name)
		name.Span = spanOfChildren(name.Children)
		p.add(n, name)
		n.Span = spanOfChildren(n.Children)
		return n
	}

	p.add(n, p.missing(lexer.KindIdent))
	p.note(p.curSpan(), "expected type name")
	n.Span = spanOfChildren(n.Children)
	return n
}

func (p *Parser) missingTypeExpr() *Node {
	n := p.alloc(KindTypeExpr)
	prim := p.alloc(KindTypePrimary)
	p.add(prim, p.missing(lexer.KindIdent))
	prim.Span = spanOfChildren(prim.Children)
	p.add(n, prim)
	n.Span = spanOfChildren(n.Children)
	p.note(p.curSpan(), "expected type expression")
	return n
}

func (p *Parser) parseValue() *Node {
	switch p.peek() {
	case lexer.KindNull:
		n := p.alloc(KindValueNull)
		p.take(n)
		n.Span = spanOfChildren(n.Children)
		return n
	case lexer.KindBoolean:
		n := p.alloc(KindValueBool)
		p.take(n)
		n.Span = spanOfChildren(n.Children)
		return n
	case lexer.KindString:
		n := p.alloc(KindValueString)
		p.take(n)
		n.Span = spanOfChildren(n.Children)
		return n
	case lexer.KindNumber:
		n := p.alloc(KindValueNumber)
		p.take(n)
		n.Span = spanOfChildren(n.Children)
		return n
	case lexer.KindLBrack:
		return p.parseArrayValue()
	case lexer.KindLBrace:
		return p.parseObjectValue()
	case lexer.KindIdent:
		if p.looksLikeStructInst() {
			return p.parseStructValue()
		}
		n := p.alloc(KindValueRef)
		p.take(n)
		n.Span = spanOfChildren(n.Children)
		return n
	default:
		n := p.alloc(KindError)
		n.Err = "expected value"
		p.note(p.curSpan(), n.Err)
		if !p.atEOF() && !valueStop(p.peek()) && !docSync(p.peek()) {
			p.takeErrorInto(n, n.Err)
		} else {
			p.add(n, p.missing(lexer.KindIdent))
		}
		n.Span = spanOfChildren(n.Children)
		return n
	}
}

func (p *Parser) looksLikeStructInst() bool {
	// Ident already at peek(). Next significant is '{' or '!' then '{'.
	k1 := p.peekAhead(1)
	if k1 == lexer.KindLBrace {
		return true
	}
	if k1 == lexer.KindBang {
		return p.peekAhead(2) == lexer.KindLBrace
	}
	return false
}

func (p *Parser) parseStructValue() *Node {
	n := p.alloc(KindValueStruct)
	p.expect(n, lexer.KindIdent)
	p.eatTrivia(n)

	if p.peek() == lexer.KindBang {
		p.expect(n, lexer.KindBang)
		p.eatTrivia(n)
	}

	p.expect(n, lexer.KindLBrace)
	p.eatTrivia(n)

	for !p.atEOF() && !p.stopped && p.peek() != lexer.KindRBrace {
		if p.peek() == lexer.KindIdent || p.peek() == lexer.KindString {
			p.add(n, p.parseStructEntry())
			p.eatTrivia(n)
			if p.peek() == lexer.KindComma {
				p.expect(n, lexer.KindComma)
				p.eatTrivia(n)
				if p.peek() == lexer.KindRBrace {
					break
				}
				continue
			}
			if p.peek() == lexer.KindRBrace {
				break
			}
			if p.peek() == lexer.KindIdent || p.peek() == lexer.KindString {
				p.add(n, p.missing(lexer.KindComma))
				p.note(p.curSpan(), "expected ',' between struct entries")
				continue
			}
			before := p.pos
			errNode := p.recoverUntil(braceCommaSync, "expected struct entry or '}'")
			if errNode != nil {
				p.add(n, errNode)
			}
			p.eatTrivia(n)
			if p.pos == before && p.peek() != lexer.KindRBrace && !p.atEOF() {
				p.add(n, p.takeError("unexpected token in struct instantiation"))
				p.eatTrivia(n)
			}
			continue
		}
		if p.peek() == lexer.KindComma {
			p.add(n, p.takeError("unexpected comma in struct instantiation"))
			p.eatTrivia(n)
			continue
		}
		before := p.pos
		errNode := p.recoverUntil(braceCommaSync, "expected struct entry")
		if errNode != nil {
			p.add(n, errNode)
		}
		p.eatTrivia(n)
		if p.peek() == lexer.KindRBrace || p.atEOF() {
			break
		}
		if p.pos == before {
			p.add(n, p.takeError("unexpected token in struct instantiation"))
			p.eatTrivia(n)
		}
	}

	p.expect(n, lexer.KindRBrace)
	n.Span = spanOfChildren(n.Children)
	return n
}

func (p *Parser) parseStructEntry() *Node {
	n := p.alloc(KindStructEntry)
	switch p.peek() {
	case lexer.KindIdent, lexer.KindString:
		p.take(n)
	default:
		p.add(n, p.missing(lexer.KindIdent))
		p.note(p.curSpan(), "expected struct entry key")
	}
	p.eatTrivia(n)

	p.expect(n, lexer.KindAssign)
	p.eatTrivia(n)

	p.add(n, p.parseValue())
	n.Span = spanOfChildren(n.Children)
	return n
}

func (p *Parser) parseArrayValue() *Node {
	n := p.alloc(KindValueArray)
	p.expect(n, lexer.KindLBrack)
	p.eatTrivia(n)

	if p.peek() == lexer.KindRBrack {
		p.expect(n, lexer.KindRBrack)
		n.Span = spanOfChildren(n.Children)
		return n
	}

	for !p.atEOF() && !p.stopped && p.peek() != lexer.KindRBrack {
		if valueStart(p.peek()) {
			p.add(n, p.parseValue())
			p.eatTrivia(n)
			if p.peek() == lexer.KindComma {
				p.expect(n, lexer.KindComma)
				p.eatTrivia(n)
				if p.peek() == lexer.KindRBrack {
					break
				}
				continue
			}
			if p.peek() == lexer.KindRBrack {
				break
			}
			if valueStart(p.peek()) {
				p.add(n, p.missing(lexer.KindComma))
				p.note(p.curSpan(), "expected ',' between array elements")
				continue
			}
			before := p.pos
			errNode := p.recoverUntil(bracketCommaSync, "expected array element or ']'")
			if errNode != nil {
				p.add(n, errNode)
			}
			p.eatTrivia(n)
			if p.pos == before && p.peek() != lexer.KindRBrack && !p.atEOF() {
				p.add(n, p.takeError("unexpected token in array"))
				p.eatTrivia(n)
			}
			continue
		}
		if p.peek() == lexer.KindComma {
			p.add(n, p.takeError("unexpected comma in array"))
			p.eatTrivia(n)
			continue
		}
		before := p.pos
		errNode := p.recoverUntil(bracketCommaSync, "expected array element")
		if errNode != nil {
			p.add(n, errNode)
		}
		p.eatTrivia(n)
		if p.peek() == lexer.KindRBrack || p.atEOF() {
			break
		}
		if p.pos == before {
			p.add(n, p.takeError("unexpected token in array"))
			p.eatTrivia(n)
		}
	}

	p.expect(n, lexer.KindRBrack)
	n.Span = spanOfChildren(n.Children)
	return n
}

func (p *Parser) parseObjectValue() *Node {
	n := p.alloc(KindValueObject)
	p.expect(n, lexer.KindLBrace)
	p.eatTrivia(n)

	if p.peek() == lexer.KindRBrace {
		p.expect(n, lexer.KindRBrace)
		n.Span = spanOfChildren(n.Children)
		return n
	}

	for !p.atEOF() && !p.stopped && p.peek() != lexer.KindRBrace {
		if p.peek() == lexer.KindIdent || p.peek() == lexer.KindString {
			p.add(n, p.parseObjectEntry())
			p.eatTrivia(n)
			if p.peek() == lexer.KindComma {
				p.expect(n, lexer.KindComma)
				p.eatTrivia(n)
				if p.peek() == lexer.KindRBrace {
					break
				}
				continue
			}
			if p.peek() == lexer.KindRBrace {
				break
			}
			if p.peek() == lexer.KindIdent || p.peek() == lexer.KindString {
				p.add(n, p.missing(lexer.KindComma))
				p.note(p.curSpan(), "expected ',' between object entries")
				continue
			}
			before := p.pos
			errNode := p.recoverUntil(braceCommaSync, "expected object entry or '}'")
			if errNode != nil {
				p.add(n, errNode)
			}
			p.eatTrivia(n)
			if p.pos == before && p.peek() != lexer.KindRBrace && !p.atEOF() {
				p.add(n, p.takeError("unexpected token in object"))
				p.eatTrivia(n)
			}
			continue
		}
		if p.peek() == lexer.KindComma {
			p.add(n, p.takeError("unexpected comma in object"))
			p.eatTrivia(n)
			continue
		}
		if isDeclKeyword(p.peek()) {
			// Bare keyword is not a valid object key; retain and continue.
			p.add(n, p.takeError("keyword is not a valid bare object key"))
			p.eatTrivia(n)
			continue
		}
		before := p.pos
		errNode := p.recoverUntil(braceCommaSync, "expected object entry")
		if errNode != nil {
			p.add(n, errNode)
		}
		p.eatTrivia(n)
		if p.peek() == lexer.KindRBrace || p.atEOF() {
			break
		}
		if p.pos == before {
			p.add(n, p.takeError("unexpected token in object"))
			p.eatTrivia(n)
		}
	}

	p.expect(n, lexer.KindRBrace)
	n.Span = spanOfChildren(n.Children)
	return n
}

func (p *Parser) parseObjectEntry() *Node {
	n := p.alloc(KindObjectEntry)
	switch p.peek() {
	case lexer.KindIdent, lexer.KindString:
		p.take(n)
	default:
		p.add(n, p.missing(lexer.KindIdent))
		p.note(p.curSpan(), "expected object key")
	}
	p.eatTrivia(n)

	p.expect(n, lexer.KindColon)
	p.eatTrivia(n)

	p.add(n, p.parseValue())
	n.Span = spanOfChildren(n.Children)
	return n
}

// --- cursor primitives ---
//
// Invariant: every non-EOF scanner token appears exactly once as a leaf.
// Trivia is always attached via eatTrivia onto the current parent before the
// next significant token is taken. expect/take never skip trivia.

func (p *Parser) atEOF() bool {
	return p.pos >= len(p.tokens) || p.tokens[p.pos].Kind == lexer.KindEOF
}

func (p *Parser) cur() lexer.Token {
	if p.pos >= len(p.tokens) {
		if len(p.tokens) == 0 {
			return lexer.Token{Kind: lexer.KindEOF}
		}
		return p.tokens[len(p.tokens)-1]
	}
	return p.tokens[p.pos]
}

func (p *Parser) curSpan() lexer.Span {
	return p.cur().Span
}

// peek returns the kind of the next significant (non-trivia) token.
func (p *Parser) peek() lexer.Kind {
	return p.peekAhead(0)
}

// peekAhead returns the kind of the n-th significant token ahead (0 = current).
func (p *Parser) peekAhead(n int) lexer.Kind {
	seen := 0
	for i := p.pos; i < len(p.tokens); i++ {
		k := p.tokens[i].Kind
		if k.IsTrivia() {
			continue
		}
		if seen == n {
			return k
		}
		seen++
	}
	return lexer.KindEOF
}

func (p *Parser) atDeclStart() bool {
	return isDeclKeyword(p.peek())
}

func (p *Parser) eatTrivia(parent *Node) {
	for !p.atEOF() && p.cur().Kind.IsTrivia() {
		parent.Children = append(parent.Children, p.leafTrivia())
	}
}

func (p *Parser) optionalSemicolon(parent *Node) {
	if p.peek() == lexer.KindSemicolon {
		p.eatTrivia(parent)
		p.expect(parent, lexer.KindSemicolon)
	}
}

func (p *Parser) alloc(kind NodeKind) *Node {
	p.nodeCount++
	if p.nodeCount > p.nodeBudget {
		p.stopped = true
		p.note(p.curSpan(), "parser node budget exceeded")
	}
	return &Node{Kind: kind, TokenIndex: -1}
}

func (p *Parser) add(parent, child *Node) {
	if child == nil {
		return
	}
	parent.Children = append(parent.Children, child)
}

// expect appends the next significant token if it matches want, otherwise a
// synthetic missing leaf. Leading trivia must already have been eaten.
func (p *Parser) expect(parent *Node, want lexer.Kind) {
	if p.peek() == want {
		p.take(parent)
		return
	}
	p.add(parent, p.missing(want))
}

// take appends the next significant token as a leaf under parent.
// Leading trivia must already have been eaten onto some parent.
func (p *Parser) take(parent *Node) {
	// If trivia remains (caller forgot eatTrivia), attach it first so bytes
	// are never dropped.
	p.eatTrivia(parent)
	if p.atEOF() {
		p.add(parent, p.missing(lexer.KindEOF))
		return
	}
	parent.Children = append(parent.Children, p.leafToken())
}

func (p *Parser) expectIdent(parent *Node, role string) {
	switch p.peek() {
	case lexer.KindIdent:
		p.take(parent)
	default:
		if isDeclKeyword(p.peek()) || p.peek() == lexer.KindBoolean || p.peek() == lexer.KindNull {
			// Keywords are not identifiers in identifier-required positions.
			err := p.alloc(KindError)
			err.Err = fmt.Sprintf("keyword cannot be used as %s", role)
			p.takeErrorInto(err, err.Err)
			err.Span = spanOfChildren(err.Children)
			p.note(err.Span, err.Err)
			p.add(parent, err)
			return
		}
		p.add(parent, p.missing(lexer.KindIdent))
		p.note(p.curSpan(), fmt.Sprintf("expected %s", role))
	}
}

func (p *Parser) leafTrivia() *Node {
	return p.leafTriviaForced()
}

func (p *Parser) leafTriviaForced() *Node {
	tok := p.cur()
	idx := p.pos
	p.pos++
	n := p.makeLeaf(KindTrivia, tok, idx)
	if tok.HasError() {
		n.Err = tok.Err
		p.noteToken(tokenErrorSpan(tok), tok.Err, tok)
	}
	return n
}

func (p *Parser) leafToken() *Node {
	return p.leafTokenForced()
}

func (p *Parser) leafTokenForced() *Node {
	tok := p.cur()
	idx := p.pos
	p.pos++
	kind := KindToken
	if tok.Kind == lexer.KindError {
		kind = KindError
	}
	n := p.makeLeaf(kind, tok, idx)
	if tok.HasError() {
		n.Err = tok.Err
		p.noteToken(tokenErrorSpan(tok), tok.Err, tok)
	}
	return n
}

func tokenErrorSpan(tok lexer.Token) lexer.Span {
	if tok.ErrSpan.End >= tok.ErrSpan.Start && (tok.ErrSpan.Start != 0 || tok.ErrSpan.End != 0 || tok.Span.Start == 0) {
		return tok.ErrSpan
	}
	return tok.Span
}

// makeLeaf creates a leaf without charging the structured node budget so
// drain and recovery can always retain source bytes.
func (p *Parser) makeLeaf(kind NodeKind, tok lexer.Token, idx int) *Node {
	return &Node{
		Kind:       kind,
		Span:       tok.Span,
		Token:      tok,
		TokenIndex: idx,
	}
}

func (p *Parser) takeEOF() *Node {
	tok := p.cur()
	idx := p.pos
	if tok.Kind == lexer.KindEOF {
		p.pos++
	}
	return p.makeLeaf(KindEOF, tok, idx)
}

func (p *Parser) takeError(msg string) *Node {
	n := p.alloc(KindError)
	n.Err = msg
	p.takeErrorInto(n, msg)
	n.Span = spanOfChildren(n.Children)
	if n.Span.Empty() {
		n.Span = p.curSpan()
	}
	p.note(n.Span, msg)
	return n
}

func (p *Parser) takeErrorInto(n *Node, msg string) {
	p.eatTrivia(n)
	if p.atEOF() {
		p.add(n, p.missing(lexer.KindIdent))
		return
	}
	leaf := p.leafToken()
	if msg != "" && leaf.Err == "" {
		leaf.Err = msg
	}
	if leaf.Kind != KindError {
		leaf.Kind = KindError
	}
	p.add(n, leaf)
}

func (p *Parser) missing(expected lexer.Kind) *Node {
	span := p.insertionSpan()
	n := p.alloc(KindMissing)
	n.Synthetic = true
	n.Expected = expected
	n.Span = span
	n.TokenIndex = -1
	n.Err = fmt.Sprintf("missing %s", expected)
	p.note(span, n.Err)
	return n
}

func (p *Parser) insertionSpan() lexer.Span {
	// Zero-width at the start of the current token (after any uneaten trivia
	// would still point at the next source byte).
	i := p.pos
	for i < len(p.tokens) && p.tokens[i].Kind.IsTrivia() {
		i++
	}
	if i >= len(p.tokens) {
		off := len(p.src)
		return lexer.Span{Start: off, End: off}
	}
	off := p.tokens[i].Span.Start
	return lexer.Span{Start: off, End: off}
}

func (p *Parser) note(span lexer.Span, msg string) {
	p.noteWithCode(span, msg, lexer.DiagnosticCodeForError(msg), lexer.DiagnosticPhaseForError(msg))
}

func (p *Parser) noteToken(span lexer.Span, msg string, token lexer.Token) {
	code := lexer.DiagnosticCodeForError(msg)
	phase := lexer.DiagnosticPhaseForError(msg)
	if token.Kind == lexer.KindError && (token.Text == "+" || token.Text == ".") {
		code = "TLPS1014"
		phase = "lexical"
	}
	p.noteWithCode(span, msg, code, phase)
}

func (p *Parser) noteWithCode(span lexer.Span, msg, code, phase string) {
	if msg == "" {
		return
	}
	if p.diagnosticsTruncated {
		return
	}
	if p.diagnosticLimit > 0 && len(p.diagnostics) >= p.diagnosticLimit {
		p.diagnostics = append(p.diagnostics, Diagnostic{
			Span:    span,
			Message: diagnosticTruncatedMessage,
			Code:    diagnosticTruncatedCode,
			Phase:   phase,
			Origin:  "parser",
		})
		p.diagnosticsTruncated = true
		return
	}
	p.diagnostics = append(p.diagnostics, Diagnostic{
		Span:    span,
		Message: msg,
		Code:    code,
		Phase:   phase,
		Origin:  "parser",
	})
}

const (
	diagnosticTruncatedCode    = "TLPS9001"
	diagnosticTruncatedMessage = "diagnostic limit reached; further diagnostics suppressed"
)

// recoverUntil retains tokens under an error node until the next significant
// token satisfies sync, or EOF. Consumes at least one significant token when
// the cursor is not already on a sync token, so recovery cannot spin.
func (p *Parser) recoverUntil(sync func(lexer.Kind) bool, msg string) *Node {
	if p.atEOF() || p.stopped {
		return nil
	}
	if sync(p.peek()) {
		return nil
	}

	n := p.alloc(KindError)
	n.Err = msg
	p.note(p.curSpan(), msg)

	// Consume through the first non-sync significant token and any following
	// non-sync material.
	for !p.atEOF() && !p.stopped {
		if p.cur().Kind.IsTrivia() {
			p.add(n, p.leafTrivia())
			continue
		}
		if sync(p.cur().Kind) {
			break
		}
		leaf := p.leafToken()
		leaf.Kind = KindError
		if leaf.Err == "" {
			leaf.Err = msg
		}
		p.add(n, leaf)
	}

	if len(n.Children) == 0 {
		return nil
	}
	n.Span = spanOfChildren(n.Children)
	return n
}

func docSync(k lexer.Kind) bool {
	switch k {
	case lexer.KindEOF, lexer.KindConst, lexer.KindStruct, lexer.KindType, lexer.KindEnum, lexer.KindDefault:
		return true
	default:
		return false
	}
}

func structBodySync(k lexer.Kind) bool {
	switch k {
	case lexer.KindEOF, lexer.KindRBrace, lexer.KindSemicolon, lexer.KindIdent:
		return true
	default:
		return isDeclKeyword(k)
	}
}

func enumBodySync(k lexer.Kind) bool {
	return structBodySync(k)
}

func braceCommaSync(k lexer.Kind) bool {
	switch k {
	case lexer.KindEOF, lexer.KindRBrace, lexer.KindComma, lexer.KindSemicolon:
		return true
	default:
		return isDeclKeyword(k)
	}
}

func bracketCommaSync(k lexer.Kind) bool {
	switch k {
	case lexer.KindEOF, lexer.KindRBrack, lexer.KindComma, lexer.KindSemicolon:
		return true
	default:
		return isDeclKeyword(k)
	}
}

func valueStart(k lexer.Kind) bool {
	switch k {
	case lexer.KindNull, lexer.KindBoolean, lexer.KindString, lexer.KindNumber,
		lexer.KindLBrack, lexer.KindLBrace, lexer.KindIdent:
		return true
	default:
		return false
	}
}

func valueStop(k lexer.Kind) bool {
	switch k {
	case lexer.KindComma, lexer.KindSemicolon, lexer.KindRBrace, lexer.KindRBrack,
		lexer.KindGT, lexer.KindEOF:
		return true
	default:
		return isDeclKeyword(k)
	}
}

func typeExprStart(k lexer.Kind) bool {
	return k == lexer.KindIdent || k == lexer.KindNull
}

func isDeclKeyword(k lexer.Kind) bool {
	switch k {
	case lexer.KindConst, lexer.KindStruct, lexer.KindType, lexer.KindEnum, lexer.KindDefault:
		return true
	default:
		return false
	}
}
