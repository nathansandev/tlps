package ast

import (
	"fmt"

	"github.com/nathansandev/tlps/go/lexer"
	"github.com/nathansandev/tlps/go/parser"
)

// Builder converts a parser CST into an unresolved AST.
//
// The builder always terminates on malformed or recovered trees and remains
// proportional to CST and token size. It returns a clear error only for
// unrecoverable structural failure (for example a nil tree). Otherwise syntax
// and scanner problems are preserved on nodes and in Document.Diagnostics for
// later resolver rejection.
type Builder struct {
	doc                  *Document
	errs                 bool
	diagnosticLimit      int
	diagnosticsTruncated bool
}

// NewBuilder returns a ready AST builder.
func NewBuilder() *Builder {
	return &Builder{}
}

// NewBuilderWithDiagnosticLimit returns a builder with a bounded diagnostic
// accumulator. The limit counts retained diagnostics before one truncation
// record, and a non-positive value preserves unbounded accumulation.
func NewBuilderWithDiagnosticLimit(maxDiagnostics int) *Builder {
	return &Builder{diagnosticLimit: maxDiagnostics}
}

// Build lowers tree into an unresolved Document.
func Build(tree *parser.Tree) (*Document, error) {
	return NewBuilder().Build(tree)
}

// BuildWithDiagnosticLimit lowers a tree while bounding diagnostic
// accumulation at the supplied limit plus one truncation record.
func BuildWithDiagnosticLimit(tree *parser.Tree, maxDiagnostics int) (*Document, error) {
	return NewBuilderWithDiagnosticLimit(maxDiagnostics).Build(tree)
}

// Build lowers tree into an unresolved Document.
func (b *Builder) Build(tree *parser.Tree) (*Document, error) {
	if tree == nil || tree.Root == nil {
		return nil, fmt.Errorf("ast: nil parse tree")
	}
	if tree.Root.Kind != parser.KindDocument {
		return nil, fmt.Errorf("ast: root node is %s, want Document", tree.Root.Kind)
	}

	b.doc = &Document{
		Source: tree.Source,
	}
	b.errs = false
	b.diagnosticsTruncated = false

	// Mirror parser diagnostics first so provenance order stays close to the CST.
	for _, d := range tree.Diagnostics {
		b.addDiag(d.Span, d.Message, d.Code, d.Phase, d.Origin)
	}

	for _, child := range tree.Root.Children {
		if child == nil {
			continue
		}
		switch child.Kind {
		case parser.KindConstDecl:
			b.doc.Declarations = append(b.doc.Declarations, b.buildConst(child))
		case parser.KindStructDecl:
			b.doc.Declarations = append(b.doc.Declarations, b.buildStruct(child))
		case parser.KindTypeDecl:
			b.doc.Declarations = append(b.doc.Declarations, b.buildType(child))
		case parser.KindEnumDecl:
			b.doc.Declarations = append(b.doc.Declarations, b.buildEnum(child))
		case parser.KindDefaultDecl:
			b.doc.Declarations = append(b.doc.Declarations, b.buildDefault(child))
		case parser.KindError:
			b.doc.Declarations = append(b.doc.Declarations, b.buildErrorDecl(child))
		case parser.KindTrivia, parser.KindEOF, parser.KindToken, parser.KindMissing:
			// Trivia and trailing punctuation are dropped from the AST.
			// Missing/error leaves at document level still mark HasErrors.
			if child.Kind == parser.KindMissing || child.Kind == parser.KindError || child.Err != "" {
				b.noteNode(child)
			}
		default:
			// Unexpected interior under document: retain as error declaration.
			b.doc.Declarations = append(b.doc.Declarations, b.buildErrorDecl(child))
		}
	}

	// Parser diagnostics were mirrored above. Builder-only notes (for example
	// string cooking) and CST error/missing observation set b.errs.
	if b.errs || len(b.doc.Diagnostics) > 0 || tree.HasErrors() {
		b.doc.HasErrors = true
	}
	return b.doc, nil
}

func (b *Builder) addDiag(span lexer.Span, msg string, metadata ...string) {
	if msg == "" {
		return
	}
	code, phase, origin := "", "", "builder"
	if len(metadata) > 0 {
		code = metadata[0]
	}
	if len(metadata) > 1 {
		phase = metadata[1]
	}
	if len(metadata) > 2 {
		origin = metadata[2]
	}
	if code == "" {
		code = lexer.DiagnosticCodeForError(msg)
	}
	if phase == "" {
		phase = lexer.DiagnosticPhaseForError(msg)
	}
	if b.diagnosticsTruncated {
		return
	}
	if code == diagnosticTruncatedCode || msg == diagnosticTruncatedMessage {
		code = diagnosticTruncatedCode
		if phase == "" {
			phase = "syntax"
		}
		b.doc.Diagnostics = append(b.doc.Diagnostics, Diagnostic{Span: span, Message: msg, Code: code, Phase: phase, Origin: origin})
		b.diagnosticsTruncated = true
		b.errs = true
		return
	}
	if b.diagnosticLimit > 0 && len(b.doc.Diagnostics) >= b.diagnosticLimit {
		b.doc.Diagnostics = append(b.doc.Diagnostics, Diagnostic{
			Span:    span,
			Message: diagnosticTruncatedMessage,
			Code:    diagnosticTruncatedCode,
			Phase:   phase,
			Origin:  "builder",
		})
		b.diagnosticsTruncated = true
		b.errs = true
		return
	}
	b.doc.Diagnostics = append(b.doc.Diagnostics, Diagnostic{Span: span, Message: msg, Code: code, Phase: phase, Origin: origin})
	b.errs = true
}

const (
	diagnosticTruncatedCode    = "TLPS9001"
	diagnosticTruncatedMessage = "diagnostic limit reached; further diagnostics suppressed"
)

// noteNode records that a CST error or missing node was observed. Parser
// diagnostics for the same nodes are already mirrored from tree.Diagnostics;
// this only sets HasErrors and does not duplicate those messages.
func (b *Builder) noteNode(n *parser.Node) {
	if n == nil {
		return
	}
	b.errs = true
}

func (b *Builder) markErr() {
	b.errs = true
}

// --- declarations ---

func (b *Builder) buildConst(n *parser.Node) *Declaration {
	d := &Declaration{
		Kind: DeclConst,
		Span: n.Span,
	}
	name, nameSpan, nameErr := b.takeName(n)
	d.Name = name
	d.NameSpan = nameSpan
	if nameErr != "" {
		d.Err = nameErr
		b.markErr()
	}

	if te := firstChildKind(n, parser.KindTypeExpr); te != nil {
		d.Type = b.buildTypeExpr(te)
		d.HasExplicitType = true
	}

	if v := firstValueChild(n); v != nil {
		d.Value = b.buildValue(v)
	} else if miss := firstMissing(n); miss != nil && d.Value == nil {
		// Missing value after '=' becomes an error value, not a silent nil.
		d.Value = b.missingValue(miss)
	}

	b.collectNestedErrors(n, &d.Err)
	return d
}

func (b *Builder) buildStruct(n *parser.Node) *Declaration {
	d := &Declaration{
		Kind: DeclStruct,
		Span: n.Span,
	}
	name, nameSpan, nameErr := b.takeName(n)
	d.Name = name
	d.NameSpan = nameSpan
	if nameErr != "" {
		d.Err = nameErr
		b.markErr()
	}

	for _, c := range n.Children {
		switch c.Kind {
		case parser.KindStructField:
			d.Fields = append(d.Fields, b.buildStructField(c))
		case parser.KindError, parser.KindMissing:
			b.noteNode(c)
			if d.Err == "" && c.Err != "" {
				d.Err = c.Err
			}
		}
	}
	b.collectNestedErrors(n, &d.Err)
	return d
}

func (b *Builder) buildStructField(n *parser.Node) *StructField {
	f := &StructField{Span: n.Span}
	name, nameSpan, nameErr := b.takeName(n)
	f.Name = name
	f.NameSpan = nameSpan
	if nameErr != "" {
		f.Err = nameErr
		b.markErr()
	}

	if te := firstChildKind(n, parser.KindTypeExpr); te != nil {
		f.Type = b.buildTypeExpr(te)
		f.HasExplicitType = true
	}
	if v := firstValueChild(n); v != nil {
		f.Default = b.buildValue(v)
	}
	b.collectNestedErrors(n, &f.Err)
	return f
}

func (b *Builder) buildType(n *parser.Node) *Declaration {
	d := &Declaration{
		Kind: DeclType,
		Span: n.Span,
	}
	name, nameSpan, nameErr := b.takeName(n)
	d.Name = name
	d.NameSpan = nameSpan
	if nameErr != "" {
		d.Err = nameErr
		b.markErr()
	}
	if te := firstChildKind(n, parser.KindTypeExpr); te != nil {
		d.Alias = b.buildTypeExpr(te)
	} else {
		d.Alias = &TypeExpr{Kind: TypeError, Span: n.Span, Err: "missing type expression"}
		b.markErr()
	}
	b.collectNestedErrors(n, &d.Err)
	return d
}

func (b *Builder) buildEnum(n *parser.Node) *Declaration {
	d := &Declaration{
		Kind: DeclEnum,
		Span: n.Span,
	}
	name, nameSpan, nameErr := b.takeName(n)
	d.Name = name
	d.NameSpan = nameSpan
	if nameErr != "" {
		d.Err = nameErr
		b.markErr()
	}
	if te := firstChildKind(n, parser.KindTypeExpr); te != nil {
		d.EnumBase = b.buildTypeExpr(te)
	}
	for _, c := range n.Children {
		switch c.Kind {
		case parser.KindEnumMember:
			d.EnumMembers = append(d.EnumMembers, b.buildEnumMember(c))
		case parser.KindError, parser.KindMissing:
			b.noteNode(c)
			if d.Err == "" && c.Err != "" {
				d.Err = c.Err
			}
		}
	}
	b.collectNestedErrors(n, &d.Err)
	return d
}

func (b *Builder) buildEnumMember(n *parser.Node) *EnumMember {
	m := &EnumMember{Span: n.Span}
	name, nameSpan, nameErr := b.takeName(n)
	m.Name = name
	m.NameSpan = nameSpan
	if nameErr != "" {
		m.Err = nameErr
		b.markErr()
	}
	if v := firstValueChild(n); v != nil {
		m.Value = b.buildValue(v)
	} else if miss := firstMissing(n); miss != nil {
		m.Value = b.missingValue(miss)
	}
	b.collectNestedErrors(n, &m.Err)
	return m
}

func (b *Builder) buildDefault(n *parser.Node) *Declaration {
	d := &Declaration{
		Kind: DeclDefault,
		Span: n.Span,
	}
	name, nameSpan, nameErr := b.takeName(n)
	d.Name = name
	d.NameSpan = nameSpan
	if nameErr != "" {
		d.Err = nameErr
		b.markErr()
	}
	// Default retains the selector spelling only; no lookup.
	b.collectNestedErrors(n, &d.Err)
	return d
}

func (b *Builder) buildErrorDecl(n *parser.Node) *Declaration {
	msg := n.Err
	if msg == "" {
		msg = "unexpected input"
	}
	b.noteNode(n)
	// Also walk nested error leaves for scanner messages.
	walkLeaves(n, func(leaf *parser.Node) {
		if leaf.Err != "" && leaf.Err != msg {
			b.addDiag(leaf.Span, leaf.Err)
		}
	})
	return &Declaration{
		Kind: DeclError,
		Span: n.Span,
		Err:  msg,
	}
}

// --- type expressions ---

func (b *Builder) buildTypeExpr(n *parser.Node) *TypeExpr {
	if n == nil {
		b.markErr()
		return &TypeExpr{Kind: TypeError, Err: "missing type expression"}
	}

	// Collect primaries under this TypeExpr (skip pipes and trivia).
	var primaries []*parser.Node
	for _, c := range n.Children {
		if c.Kind == parser.KindTypePrimary {
			primaries = append(primaries, c)
		} else if c.Kind == parser.KindError || c.Kind == parser.KindMissing {
			b.noteNode(c)
		}
	}

	if len(primaries) == 0 {
		b.markErr()
		te := &TypeExpr{Kind: TypeError, Span: n.Span, Err: "missing type expression"}
		if n.Err != "" {
			te.Err = n.Err
		}
		return te
	}

	if len(primaries) == 1 {
		return b.buildTypePrimary(primaries[0])
	}

	union := &TypeExpr{
		Kind: TypeUnion,
		Span: n.Span,
	}
	for _, p := range primaries {
		union.Branches = append(union.Branches, b.buildTypePrimary(p))
	}
	return union
}

func (b *Builder) buildTypePrimary(n *parser.Node) *TypeExpr {
	if n == nil {
		b.markErr()
		return &TypeExpr{Kind: TypeError, Err: "missing type primary"}
	}
	for _, c := range n.Children {
		switch c.Kind {
		case parser.KindTypeName:
			return b.buildTypeName(c)
		case parser.KindTypeConstructor:
			return b.buildTypeConstructor(c)
		case parser.KindMissing:
			b.noteNode(c)
			return &TypeExpr{
				Kind: TypeError,
				Span: c.Span,
				Err:  missingMsg(c),
			}
		case parser.KindError:
			b.noteNode(c)
			return &TypeExpr{
				Kind: TypeError,
				Span: c.Span,
				Err:  errMsg(c, "malformed type"),
			}
		}
	}
	b.markErr()
	return &TypeExpr{Kind: TypeError, Span: n.Span, Err: "missing type primary"}
}

func (b *Builder) buildTypeName(n *parser.Node) *TypeExpr {
	te := &TypeExpr{Kind: TypeName, Span: n.Span}
	tok := firstSignificantToken(n)
	if tok == nil {
		if miss := firstMissing(n); miss != nil {
			b.noteNode(miss)
			te.Kind = TypeError
			te.Err = missingMsg(miss)
			te.Span = miss.Span
			return te
		}
		b.markErr()
		te.Kind = TypeError
		te.Err = "missing type name"
		return te
	}
	if tok.Kind == parser.KindError || tok.Token.Kind == lexer.KindError {
		b.noteNode(tok)
		te.Kind = TypeError
		te.Err = errMsg(tok, "malformed type name")
		te.Span = tok.Span
		// Retain any recoverable spelling.
		if tok.Token.Text != "" {
			te.Name = tok.Token.Text
			te.NameSpan = tok.Span
		}
		return te
	}
	te.Name = tok.Token.Text
	te.NameSpan = tok.Span
	if tok.Err != "" {
		te.Err = tok.Err
		b.addDiag(tok.Span, tok.Err)
	}
	return te
}

func (b *Builder) buildTypeConstructor(n *parser.Node) *TypeExpr {
	te := &TypeExpr{Kind: TypeConstructor, Span: n.Span}
	// First significant token is the constructor name.
	nameTok := firstSignificantToken(n)
	if nameTok == nil || nameTok.IsMissing() {
		b.markErr()
		te.Kind = TypeError
		te.Err = "missing type constructor name"
		if nameTok != nil {
			te.Err = missingMsg(nameTok)
			te.Span = nameTok.Span
		}
		return te
	}
	te.Name = nameTok.Token.Text
	te.NameSpan = nameTok.Span

	for _, c := range n.Children {
		if c.Kind == parser.KindTypeExpr {
			te.Args = append(te.Args, b.buildTypeExpr(c))
		} else if c.Kind == parser.KindError || c.Kind == parser.KindMissing {
			b.noteNode(c)
			if te.Err == "" {
				te.Err = errMsg(c, missingMsg(c))
			}
		}
	}
	return te
}

// --- values ---

func (b *Builder) buildValue(n *parser.Node) *Value {
	if n == nil {
		b.markErr()
		return &Value{Kind: ValueError, Err: "missing value"}
	}
	switch n.Kind {
	case parser.KindValueNull:
		return b.buildNull(n)
	case parser.KindValueBool:
		return b.buildBool(n)
	case parser.KindValueString:
		return b.buildString(n)
	case parser.KindValueNumber:
		return b.buildNumber(n)
	case parser.KindValueRef:
		return b.buildRef(n)
	case parser.KindValueArray:
		return b.buildArray(n)
	case parser.KindValueObject:
		return b.buildObject(n)
	case parser.KindValueStruct:
		return b.buildStructValue(n)
	case parser.KindError:
		return b.buildErrorValue(n)
	case parser.KindMissing:
		return b.missingValue(n)
	default:
		b.markErr()
		v := &Value{Kind: ValueError, Span: n.Span, Err: "unexpected value node " + n.Kind.String()}
		b.addDiag(n.Span, v.Err)
		return v
	}
}

func (b *Builder) buildNull(n *parser.Node) *Value {
	v := &Value{Kind: ValueNull, Span: n.Span}
	if tok := firstSignificantToken(n); tok != nil && tok.Err != "" {
		v.Err = tok.Err
		b.addDiag(tok.Span, tok.Err)
	}
	b.collectNestedErrors(n, &v.Err)
	return v
}

func (b *Builder) buildBool(n *parser.Node) *Value {
	v := &Value{Kind: ValueBool, Span: n.Span}
	tok := firstSignificantToken(n)
	if tok == nil {
		b.markErr()
		v.Kind = ValueError
		v.Err = "missing boolean literal"
		return v
	}
	switch tok.Token.Text {
	case "true":
		v.Bool = true
	case "false":
		v.Bool = false
	default:
		// Retain spelling under error rather than inventing a bool.
		v.Kind = ValueError
		v.Err = "invalid boolean literal"
		v.Raw = tok.Token.Text
		b.addDiag(tok.Span, v.Err)
	}
	if tok.Err != "" {
		if v.Err == "" {
			v.Err = tok.Err
		}
		b.addDiag(tok.Span, tok.Err)
	}
	return v
}

func (b *Builder) buildString(n *parser.Node) *Value {
	v := &Value{Kind: ValueString, Span: n.Span}
	tok := firstSignificantToken(n)
	if tok == nil {
		if miss := firstMissing(n); miss != nil {
			return b.missingValue(miss)
		}
		b.markErr()
		v.Kind = ValueError
		v.Err = "missing string literal"
		return v
	}
	v.Raw = tok.Token.Text
	cooked, cookErr, cookErrOffset, hasCookErrOffset := cookStringLiteralWithOffset(v.Raw)
	v.Cooked = cooked
	// Prefer scanner error message when present; cooking may repeat it.
	if tok.Err != "" {
		v.CookErr = tok.Err
		v.CookErrSpan = nodeErrorSpan(tok)
		b.addDiag(v.CookErrSpan, tok.Err)
	} else if cookErr != "" {
		v.CookErr = cookErr
		v.CookErrSpan = relativeErrorSpan(tok.Span, cookErrOffset, hasCookErrOffset)
		b.addDiag(v.CookErrSpan, cookErr)
	}
	return v
}

func (b *Builder) buildNumber(n *parser.Node) *Value {
	v := &Value{Kind: ValueNumber, Span: n.Span}
	tok := firstSignificantToken(n)
	if tok == nil {
		if miss := firstMissing(n); miss != nil {
			return b.missingValue(miss)
		}
		b.markErr()
		v.Kind = ValueError
		v.Err = "missing number literal"
		return v
	}
	// Numbers remain raw lexemes; no range or form classification here.
	v.Raw = tok.Token.Text
	if tok.Err != "" {
		v.Err = tok.Err
		b.addDiag(tok.Span, tok.Err)
	}
	return v
}

func (b *Builder) buildRef(n *parser.Node) *Value {
	v := &Value{Kind: ValueRef, Span: n.Span}
	tok := firstSignificantToken(n)
	if tok == nil {
		if miss := firstMissing(n); miss != nil {
			return b.missingValue(miss)
		}
		b.markErr()
		v.Kind = ValueError
		v.Err = "missing reference"
		return v
	}
	if tok.IsMissing() || tok.Kind == parser.KindError {
		b.noteNode(tok)
		v.Kind = ValueError
		v.Err = errMsg(tok, "malformed reference")
		if tok.Token.Text != "" {
			v.Name = tok.Token.Text
			v.NameSpan = tok.Span
		}
		return v
	}
	v.Name = tok.Token.Text
	v.NameSpan = tok.Span
	if tok.Err != "" {
		v.Err = tok.Err
		b.addDiag(tok.Span, tok.Err)
	}
	return v
}

func (b *Builder) buildArray(n *parser.Node) *Value {
	v := &Value{Kind: ValueArray, Span: n.Span}
	for _, c := range n.Children {
		switch c.Kind {
		case parser.KindValueNull, parser.KindValueBool, parser.KindValueString,
			parser.KindValueNumber, parser.KindValueRef, parser.KindValueArray,
			parser.KindValueObject, parser.KindValueStruct, parser.KindError:
			v.Elements = append(v.Elements, b.buildValue(c))
		case parser.KindMissing:
			// Missing commas are punctuation; missing values become error elements.
			if c.Expected == lexer.KindIdent || c.Expected == lexer.KindString ||
				c.Expected == lexer.KindNumber || c.Expected == lexer.KindBoolean ||
				c.Expected == lexer.KindNull {
				v.Elements = append(v.Elements, b.missingValue(c))
			} else {
				b.noteNode(c)
			}
		}
	}
	b.collectNestedErrors(n, &v.Err)
	return v
}

func (b *Builder) buildObject(n *parser.Node) *Value {
	v := &Value{Kind: ValueObject, Span: n.Span}
	for _, c := range n.Children {
		switch c.Kind {
		case parser.KindObjectEntry:
			v.Entries = append(v.Entries, b.buildEntry(c, EntryObject))
		case parser.KindError:
			v.Entries = append(v.Entries, b.buildErrorEntry(c, EntryObject))
		case parser.KindMissing:
			b.noteNode(c)
		}
	}
	b.collectNestedErrors(n, &v.Err)
	return v
}

func (b *Builder) buildStructValue(n *parser.Node) *Value {
	// Name{...} and Name!{...} remain struct-instantiation nodes even when
	// the name is undeclared. No schema lookup is performed here.
	v := &Value{Kind: ValueStruct, Span: n.Span}

	nameTok := firstSignificantToken(n)
	if nameTok == nil || nameTok.IsMissing() {
		b.markErr()
		v.Err = "missing struct name"
		if nameTok != nil {
			v.Err = missingMsg(nameTok)
			b.noteNode(nameTok)
		}
	} else if nameTok.Kind == parser.KindError {
		b.noteNode(nameTok)
		v.Err = errMsg(nameTok, "malformed struct name")
		if nameTok.Token.Text != "" {
			v.StructName = nameTok.Token.Text
			v.StructNameSpan = nameTok.Span
		}
	} else {
		v.StructName = nameTok.Token.Text
		v.StructNameSpan = nameTok.Span
	}

	// Detect forced '!' token among children.
	for _, c := range n.Children {
		if c.Kind == parser.KindToken && c.Token.Kind == lexer.KindBang {
			v.Forced = true
			break
		}
	}

	for _, c := range n.Children {
		switch c.Kind {
		case parser.KindStructEntry:
			v.Entries = append(v.Entries, b.buildEntry(c, EntryStruct))
		case parser.KindError:
			v.Entries = append(v.Entries, b.buildErrorEntry(c, EntryStruct))
		case parser.KindMissing:
			// Missing commas noted; missing keys handled inside entries.
			b.noteNode(c)
		}
	}
	b.collectNestedErrors(n, &v.Err)
	return v
}

func (b *Builder) buildEntry(n *parser.Node, kind EntryKind) *Entry {
	e := &Entry{Kind: kind, Span: n.Span}

	keyNode := firstKeyNode(n)
	if keyNode == nil {
		if miss := firstMissing(n); miss != nil {
			b.noteNode(miss)
			e.Err = missingMsg(miss)
			e.Kind = EntryError
		} else {
			b.markErr()
			e.Err = "missing entry key"
			e.Kind = EntryError
		}
	} else {
		b.fillEntryKey(e, keyNode)
	}

	if v := firstValueChild(n); v != nil {
		e.Value = b.buildValue(v)
	} else if miss := firstMissingValue(n); miss != nil {
		e.Value = b.missingValue(miss)
	}

	b.collectNestedErrors(n, &e.Err)
	return e
}

func (b *Builder) fillEntryKey(e *Entry, keyNode *parser.Node) {
	if keyNode.IsMissing() {
		b.noteNode(keyNode)
		e.Kind = EntryError
		e.Err = missingMsg(keyNode)
		e.KeySpan = keyNode.Span
		return
	}
	if keyNode.Kind == parser.KindError {
		b.noteNode(keyNode)
		e.Kind = EntryError
		e.Err = errMsg(keyNode, "malformed entry key")
		e.KeySpan = keyNode.Span
		if keyNode.Token.Text != "" {
			e.Key = keyNode.Token.Text
			e.KeyRaw = keyNode.Token.Text
		}
		return
	}

	tok := keyNode.Token
	e.KeySpan = keyNode.Span
	switch tok.Kind {
	case lexer.KindString:
		e.KeyQuoted = true
		e.KeyRaw = tok.Text
		cooked, cookErr, cookErrOffset, hasCookErrOffset := cookStringLiteralWithOffset(tok.Text)
		e.KeyCooked = cooked
		e.Key = cooked
		if tok.Err != "" {
			e.KeyCookErr = tok.Err
			e.KeyCookErrSpan = scannerErrorSpan(tok)
			b.addDiag(e.KeyCookErrSpan, tok.Err)
		} else if cookErr != "" {
			e.KeyCookErr = cookErr
			e.KeyCookErrSpan = relativeErrorSpan(tok.Span, cookErrOffset, hasCookErrOffset)
			b.addDiag(e.KeyCookErrSpan, cookErr)
		}
	case lexer.KindIdent:
		e.KeyQuoted = false
		e.Key = tok.Text
		e.KeyCooked = tok.Text
	default:
		// Unexpected key token kind: retain spelling under error.
		e.Kind = EntryError
		e.Err = "invalid entry key"
		e.Key = tok.Text
		e.KeyRaw = tok.Text
		b.addDiag(keyNode.Span, e.Err)
	}
	if tok.Err != "" && e.KeyCookErr == "" && tok.Kind != lexer.KindString {
		e.Err = tok.Err
		b.addDiag(keyNode.Span, tok.Err)
	}
}

func nodeErrorSpan(tok *parser.Node) lexer.Span {
	if tok == nil {
		return lexer.Span{}
	}
	if tok.Token.Err != "" && (tok.Token.ErrSpan.Start != 0 || tok.Token.ErrSpan.End != 0 || tok.Token.Span.Start == 0) {
		return tok.Token.ErrSpan
	}
	return tok.Span
}

func scannerErrorSpan(tok lexer.Token) lexer.Span {
	if tok.Err != "" && (tok.ErrSpan.Start != 0 || tok.ErrSpan.End != 0 || tok.Span.Start == 0) {
		return tok.ErrSpan
	}
	return tok.Span
}

func relativeErrorSpan(span lexer.Span, offset int, hasOffset bool) lexer.Span {
	if !hasOffset {
		return span
	}
	if offset < 0 {
		offset = 0
	}
	start := span.Start + offset
	if start > span.End {
		start = span.End
	}
	end := start + 1
	if end > span.End {
		end = span.End
	}
	return lexer.Span{Start: start, End: end}
}

func (b *Builder) buildErrorEntry(n *parser.Node, kind EntryKind) *Entry {
	msg := errMsg(n, "unexpected input in entries")
	b.noteNode(n)
	return &Entry{
		Kind: EntryError,
		Span: n.Span,
		Err:  msg,
	}
}

func (b *Builder) buildErrorValue(n *parser.Node) *Value {
	msg := errMsg(n, "expected value")
	b.noteNode(n)
	v := &Value{
		Kind: ValueError,
		Span: n.Span,
		Err:  msg,
	}
	// Retain any nested token spelling for debugging without treating it as valid.
	if tok := firstSignificantToken(n); tok != nil && tok.Token.Text != "" {
		v.Raw = tok.Token.Text
		v.Name = tok.Token.Text
		v.NameSpan = tok.Span
	}
	walkLeaves(n, func(leaf *parser.Node) {
		if leaf.Err != "" && leaf.Err != msg {
			b.addDiag(leaf.Span, leaf.Err)
		}
	})
	return v
}

func (b *Builder) missingValue(n *parser.Node) *Value {
	b.noteNode(n)
	return &Value{
		Kind: ValueError,
		Span: n.Span,
		Err:  missingMsg(n),
	}
}

// --- CST helpers ---

// collectNestedErrors marks error provenance on dest when direct child error
// or missing nodes were not lowered into dedicated AST children. Parser
// diagnostics already cover the messages.
func (b *Builder) collectNestedErrors(n *parser.Node, dest *string) {
	if n == nil {
		return
	}
	for _, c := range n.Children {
		switch c.Kind {
		case parser.KindError, parser.KindMissing:
			b.noteNode(c)
			if dest != nil && *dest == "" {
				if c.Err != "" {
					*dest = c.Err
				} else if c.IsMissing() {
					*dest = missingMsg(c)
				}
			}
		case parser.KindToken:
			if c.Token.HasError() {
				b.noteNode(c)
				if dest != nil && *dest == "" {
					*dest = c.Err
				}
			}
		}
	}
}

// takeName finds the first identifier (or error/missing stand-in) that serves
// as a declaration or member name under n.
func (b *Builder) takeName(n *parser.Node) (name string, span lexer.Span, err string) {
	for _, c := range n.Children {
		switch c.Kind {
		case parser.KindToken:
			if c.Token.Kind == lexer.KindIdent {
				return c.Token.Text, c.Span, c.Err
			}
			// Keywords and other tokens are not names; keep scanning for the
			// dedicated name position (first ident after the keyword).
			if c.Token.Kind == lexer.KindConst || c.Token.Kind == lexer.KindStruct ||
				c.Token.Kind == lexer.KindType || c.Token.Kind == lexer.KindEnum ||
				c.Token.Kind == lexer.KindDefault {
				continue
			}
		case parser.KindMissing:
			if c.Expected == lexer.KindIdent {
				b.noteNode(c)
				return "", c.Span, missingMsg(c)
			}
		case parser.KindError:
			// Keyword-as-name or other rejected name token.
			b.noteNode(c)
			text := c.Token.Text
			if text == "" {
				// Error group: try first leaf text.
				if leaf := firstSignificantToken(c); leaf != nil {
					text = leaf.Token.Text
					return text, leaf.Span, errMsg(c, "invalid name")
				}
			}
			return text, c.Span, errMsg(c, "invalid name")
		case parser.KindTypeExpr, parser.KindStructField, parser.KindEnumMember,
			parser.KindValueNull, parser.KindValueBool, parser.KindValueString,
			parser.KindValueNumber, parser.KindValueRef, parser.KindValueArray,
			parser.KindValueObject, parser.KindValueStruct:
			// Past the name position.
			return "", lexer.Span{}, "missing name"
		}
	}
	b.markErr()
	return "", n.Span, "missing name"
}

func firstChildKind(n *parser.Node, kind parser.NodeKind) *parser.Node {
	if n == nil {
		return nil
	}
	for _, c := range n.Children {
		if c.Kind == kind {
			return c
		}
	}
	return nil
}

func firstValueChild(n *parser.Node) *parser.Node {
	if n == nil {
		return nil
	}
	for _, c := range n.Children {
		switch c.Kind {
		case parser.KindValueNull, parser.KindValueBool, parser.KindValueString,
			parser.KindValueNumber, parser.KindValueRef, parser.KindValueArray,
			parser.KindValueObject, parser.KindValueStruct, parser.KindError:
			return c
		}
	}
	return nil
}

func firstMissing(n *parser.Node) *parser.Node {
	if n == nil {
		return nil
	}
	for _, c := range n.Children {
		if c.IsMissing() {
			return c
		}
	}
	return nil
}

func firstMissingValue(n *parser.Node) *parser.Node {
	if n == nil {
		return nil
	}
	// Prefer a missing token that stands for a value, not punctuation.
	for _, c := range n.Children {
		if !c.IsMissing() {
			continue
		}
		switch c.Expected {
		case lexer.KindIdent, lexer.KindString, lexer.KindNumber,
			lexer.KindBoolean, lexer.KindNull, lexer.KindLBrace, lexer.KindLBrack:
			return c
		}
	}
	return nil
}

func firstSignificantToken(n *parser.Node) *parser.Node {
	if n == nil {
		return nil
	}
	for _, c := range n.Children {
		switch c.Kind {
		case parser.KindToken, parser.KindError:
			if c.Kind == parser.KindError && len(c.Children) > 0 {
				if leaf := firstSignificantToken(c); leaf != nil {
					return leaf
				}
				continue
			}
			if c.Token.Kind.IsTrivia() {
				continue
			}
			return c
		case parser.KindMissing:
			return c
		}
	}
	// Leaf that is itself a token-bearing node.
	if n.IsLeaf() && (n.Kind == parser.KindToken || n.Kind == parser.KindError) && !n.Token.Kind.IsTrivia() {
		return n
	}
	return nil
}

func firstKeyNode(n *parser.Node) *parser.Node {
	if n == nil {
		return nil
	}
	for _, c := range n.Children {
		switch c.Kind {
		case parser.KindToken:
			switch c.Token.Kind {
			case lexer.KindIdent, lexer.KindString:
				return c
			}
		case parser.KindMissing:
			if c.Expected == lexer.KindIdent || c.Expected == lexer.KindString {
				return c
			}
		case parser.KindError:
			return c
		}
	}
	return nil
}

func missingMsg(n *parser.Node) string {
	if n == nil {
		return "missing token"
	}
	if n.Err != "" {
		return n.Err
	}
	return fmt.Sprintf("missing %s", n.Expected)
}

func errMsg(n *parser.Node, fallback string) string {
	if n != nil && n.Err != "" {
		return n.Err
	}
	return fallback
}

func walkLeaves(n *parser.Node, fn func(*parser.Node)) {
	if n == nil {
		return
	}
	if len(n.Children) == 0 {
		fn(n)
		return
	}
	for _, c := range n.Children {
		walkLeaves(c, fn)
	}
}
