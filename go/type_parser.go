package tlps

import (
	"fmt"

	"github.com/nathansandev/tlps/go/token"
)

// ParseType parses a standalone portable type expression containing only
// builtin and composite types. Named types require a document namespace and
// are resolved by schema declarations instead.
func ParseType(expression string) (*Type, error) {
	d := newDecoder("type __tlps_type = " + expression + ";")
	if err := d.parseTypeDeclaration(); err != nil {
		return nil, err
	}
	if d.peekIs(token.SEMICOLON) {
		d.nextToken()
	}
	if d.peekToken.Type != token.EOF {
		return nil, d.newDecodeError(d.peekToken.Position, "unexpected token after type expression")
	}
	if len(d.declarationRecords) != 1 {
		return nil, d.newDecodeError(d.peekToken.Position, "unexpected declaration state")
	}
	// The declared type is the resolved right-hand side: the underlying
	// target for aliases and the branch union for named unions.
	return d.declarationRecords[0].declaredType, nil
}

// parseTypeExpression parses a type expression with union as the outermost
// operator. The decoder's current token is the first token of the expression,
// and on success it is the final token belonging to that expression.
func (d *decoder) parseTypeExpression() (*Type, error) {
	if d.typeDepth >= d.limits.MaxTypeDepth {
		return nil, d.newTaggedError(d.curToken.Position, ErrTypeDepth, "maximum type expression depth exceeded")
	}
	d.typeDepth++
	defer func() { d.typeDepth-- }()

	left, err := d.parseTypePrimary()
	if err != nil {
		return nil, err
	}
	branches := []*Type{left}
	for d.peekIs(token.PIPE) {
		if len(branches) == 1 {
			if d.totalUnionBranches >= d.limits.MaxTotalUnionBranches {
				return nil, d.newDecodeError(d.curToken.Position, "total union branch limit exceeded")
			}
			d.totalUnionBranches++
		}
		d.nextToken()
		if !d.advanceTypeStart() {
			return nil, d.allErrors()
		}
		right, err := d.parseTypePrimary()
		if err != nil {
			return nil, err
		}
		if d.totalUnionBranches >= d.limits.MaxTotalUnionBranches {
			return nil, d.newDecodeError(d.curToken.Position, "total union branch limit exceeded")
		}
		branches = append(branches, right)
		d.totalUnionBranches++
		if len(branches) > d.limits.MaxUnionBranches {
			return nil, d.newDecodeError(d.curToken.Position, "union branch limit exceeded")
		}
	}
	if len(branches) == 1 {
		return left, nil
	}
	return unionType(branches, ""), nil
}

func (d *decoder) advanceTypeStart() bool {
	if d.peekToken.Type == token.EOF {
		d.appendError(d.newDecodeError(d.peekToken.Position, "expected type expression, got EOF"))
		return false
	}
	d.nextToken()
	return true
}

func (d *decoder) parseTypePrimary() (*Type, error) {
	d.typeNodes++
	if d.typeNodes > d.limits.MaxTypeNodes {
		return nil, d.newDecodeError(d.curToken.Position, "type node limit exceeded")
	}
	if d.curToken.Type != token.IDENT && d.curToken.Type != token.NULL {
		return nil, d.newDecodeError(d.curToken.Position, "expected type name, got %s", d.curToken.Type)
	}
	name := d.curToken.Literal
	if d.peekIs(token.LT) {
		if name != "array" && name != "map" && name != "tuple" && name != "optional" {
			return nil, d.newTaggedError(d.curToken.Position, ErrUnknownType, "type constructor %q is not portable", name)
		}
		d.nextToken() // <
		if !d.advanceTypeStart() {
			return nil, d.allErrors()
		}
		args := make([]*Type, 0, 2)
		for {
			arg, err := d.parseTypeExpression()
			if err != nil {
				return nil, err
			}
			args = append(args, arg)
			if d.peekIs(token.COMMA) {
				d.nextToken()
				if d.peekIs(token.GT) {
					if name != "tuple" {
						return nil, d.newTaggedError(d.curToken.Position, ErrTypeArity, "%s accepts exactly one type argument", name)
					}
					break
				}
				if !d.advanceTypeStart() {
					return nil, d.allErrors()
				}
				continue
			}
			break
		}
		closingPos := d.curToken.Position
		if !d.expectPeek(token.GT) {
			return nil, d.allErrors()
		}
		switch name {
		case "array", "map", "optional":
			if len(args) != 1 {
				return nil, d.newTaggedError(d.curToken.Position, ErrTypeArity, "%s requires exactly one type argument", name)
			}
			if name == "optional" && effectiveOptional(args[0]) {
				return nil, d.newTaggedError(closingPos, ErrInvalidOptional, "optional cannot contain optional")
			}
			return compositeType(TypeKind(name), args[0]), nil
		case "tuple":
			if len(args) == 0 {
				return nil, d.newTaggedError(d.curToken.Position, ErrTypeArity, "tuple requires at least one type argument")
			}
			return compositeType(TypeTuple, args...), nil
		}
	}
	if builtin := BuiltinType(name); builtin != nil {
		return builtin, nil
	}
	if d.typeRegistry == nil {
		return nil, d.newTaggedError(d.curToken.Position, ErrUnknownType, "unknown type %q", name)
	}
	if resolved := d.typeRegistry[name]; resolved != nil {
		return resolved, nil
	}
	return nil, d.newTaggedError(d.curToken.Position, ErrUnknownType, "unknown type %q", name)
}

func unionIdentity(branches []*Type) string {
	parts := make([]string, len(branches))
	for i, branch := range branches {
		parts[i] = branch.Identity()
	}
	return "union:" + fmt.Sprint(parts)
}
