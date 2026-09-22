// Package parser implements an error-tolerant concrete syntax tree (CST) for
// TLPS source. It sits between the lossless lexer and the unresolved AST
// builder. The package performs no name resolution, schema lookup, type
// inference, validation, default application, union selection, or reflection
// conversion.
//
// Stage packages are importable like go/lexer but are not a supported root
// public API contract.
package parser

import (
	"github.com/nathansandev/tlps/go/lexer"
)

// NodeKind classifies a CST node: a grammar production, a leaf token, a
// synthetic missing token, or an error group that retains unexpected input.
type NodeKind uint16

const (
	// Leaf and recovery kinds.
	KindError NodeKind = iota // retained unexpected or scanner-error leaf/group
	KindMissing               // zero-width synthetic expected token
	KindToken                 // significant non-trivia scanner token
	KindTrivia                // whitespace or comment leaf
	KindEOF                   // terminal EOF marker leaf

	// Document and declarations.
	KindDocument
	KindConstDecl
	KindStructDecl
	KindTypeDecl
	KindEnumDecl
	KindDefaultDecl

	// Declaration body pieces.
	KindStructField
	KindEnumMember
	KindObjectEntry
	KindStructEntry

	// Type expressions.
	KindTypeExpr // possibly unioned primaries
	KindTypePrimary
	KindTypeName
	KindTypeConstructor // array/map/tuple/optional <...>

	// Values.
	KindValueNull
	KindValueBool
	KindValueString
	KindValueNumber
	KindValueRef // bare identifier reference
	KindValueArray
	KindValueObject
	KindValueStruct // Name{...} or Name!{...}
)

// String returns a stable name for the node kind.
func (k NodeKind) String() string {
	switch k {
	case KindError:
		return "Error"
	case KindMissing:
		return "Missing"
	case KindToken:
		return "Token"
	case KindTrivia:
		return "Trivia"
	case KindEOF:
		return "EOF"
	case KindDocument:
		return "Document"
	case KindConstDecl:
		return "ConstDecl"
	case KindStructDecl:
		return "StructDecl"
	case KindTypeDecl:
		return "TypeDecl"
	case KindEnumDecl:
		return "EnumDecl"
	case KindDefaultDecl:
		return "DefaultDecl"
	case KindStructField:
		return "StructField"
	case KindEnumMember:
		return "EnumMember"
	case KindObjectEntry:
		return "ObjectEntry"
	case KindStructEntry:
		return "StructEntry"
	case KindTypeExpr:
		return "TypeExpr"
	case KindTypePrimary:
		return "TypePrimary"
	case KindTypeName:
		return "TypeName"
	case KindTypeConstructor:
		return "TypeConstructor"
	case KindValueNull:
		return "ValueNull"
	case KindValueBool:
		return "ValueBool"
	case KindValueString:
		return "ValueString"
	case KindValueNumber:
		return "ValueNumber"
	case KindValueRef:
		return "ValueRef"
	case KindValueArray:
		return "ValueArray"
	case KindValueObject:
		return "ValueObject"
	case KindValueStruct:
		return "ValueStruct"
	default:
		return "Unknown"
	}
}

// Node is one CST element. Interior nodes hold ordered children. Leaves hold a
// scanner token (or synthetic/error metadata). Concatenating non-synthetic leaf
// Text in tree order reproduces the original source byte-for-byte.
type Node struct {
	Kind     NodeKind
	Span     lexer.Span
	Children []*Node

	// Token is set for leaves backed by the scanner stream (including trivia
	// and scanner KindError records). Synthetic missing leaves leave Token zero.
	Token lexer.Token

	// TokenIndex is the index into Tree.Tokens for non-synthetic leaves, or -1.
	TokenIndex int

	// Synthetic marks a zero-width missing expected token.
	Synthetic bool

	// Expected is the token kind that was required when Synthetic is true.
	Expected lexer.Kind

	// Err carries a scanner or parser diagnostic message for error leaves.
	Err string
}

// IsLeaf reports whether the node has no children.
func (n *Node) IsLeaf() bool {
	return n == nil || len(n.Children) == 0
}

// IsError reports whether this node is an error group or error leaf.
func (n *Node) IsError() bool {
	return n != nil && n.Kind == KindError
}

// IsMissing reports whether this is a synthetic missing token.
func (n *Node) IsMissing() bool {
	return n != nil && n.Synthetic && n.Kind == KindMissing
}

// Tree is a complete CST for one source buffer.
type Tree struct {
	// Root is the document node. It is never nil after Parse.
	Root *Node

	// Source is the original input bytes retained for reconstruction checks.
	Source []byte

	// Tokens is the complete lossless scanner stream, including trailing EOF.
	Tokens []lexer.Token

	// Diagnostics collects parser recovery notes. Scanner errors also appear as
	// KindError leaves; their messages are mirrored here when encountered.
	Diagnostics []Diagnostic
}

// Diagnostic is a parser or mirrored scanner message with a half-open span.
type Diagnostic struct {
	Span    lexer.Span
	Message string
	Code    string
	Phase   string
	Origin  string
}

// Reconstruct returns the original source by concatenating non-synthetic leaf
// token text in document order. Synthetic missing tokens contribute nothing.
// The result matches Source byte-for-byte when the tree was built from a
// complete scanner stream over that source.
func (t *Tree) Reconstruct() []byte {
	if t == nil || t.Root == nil {
		return nil
	}
	n := 0
	walkLeaves(t.Root, func(leaf *Node) {
		if leaf.Synthetic || leaf.Kind == KindEOF || leaf.Kind == KindMissing {
			return
		}
		n += len(leaf.Token.Text)
	})
	out := make([]byte, 0, n)
	walkLeaves(t.Root, func(leaf *Node) {
		if leaf.Synthetic || leaf.Kind == KindEOF || leaf.Kind == KindMissing {
			return
		}
		out = append(out, leaf.Token.Text...)
	})
	return out
}

// Leaves returns every leaf node in document order.
func (t *Tree) Leaves() []*Node {
	if t == nil || t.Root == nil {
		return nil
	}
	var out []*Node
	walkLeaves(t.Root, func(leaf *Node) {
		out = append(out, leaf)
	})
	return out
}

func walkLeaves(n *Node, fn func(*Node)) {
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

// HasErrors reports whether the tree contains any error node or diagnostic.
func (t *Tree) HasErrors() bool {
	if t == nil {
		return false
	}
	if len(t.Diagnostics) > 0 {
		return true
	}
	return nodeHasError(t.Root)
}

func nodeHasError(n *Node) bool {
	if n == nil {
		return false
	}
	if n.Kind == KindError || n.Kind == KindMissing || n.Err != "" {
		return true
	}
	for _, c := range n.Children {
		if nodeHasError(c) {
			return true
		}
	}
	return false
}

func spanOfChildren(children []*Node) lexer.Span {
	if len(children) == 0 {
		return lexer.Span{}
	}
	start := children[0].Span.Start
	end := children[0].Span.End
	for _, c := range children[1:] {
		if c.Span.Start < start {
			start = c.Span.Start
		}
		if c.Span.End > end {
			end = c.Span.End
		}
	}
	return lexer.Span{Start: start, End: end}
}
