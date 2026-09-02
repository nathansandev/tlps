package tlps

import "github.com/nathansandev/tlps/token"

func (d *decoder) addDeclaration(record *Declaration) {
	record.index = len(d.declarationRecords)
	d.declarationRecords = append(d.declarationRecords, record)
}

func (d *decoder) addConstDeclaration(name string, pos token.Position, declared, inferred *Type, value *positionedValue, refPos token.Position) {
	d.addDeclaration(&Declaration{kind: DeclarationConst, name: name, span: SourceSpan{Start: pos, End: d.curToken.Position}, declaredType: declared, inferredType: inferred, value: value, refPos: refPos})
}

func (d *decoder) parseTypeDeclaration() error {
	d.declarations++
	if d.declarations > d.limits.MaxDeclarations {
		return d.newDecodeError(d.curToken.Position, "declaration limit exceeded")
	}
	if !d.expectPeek(token.IDENT) {
		return d.allErrors()
	}
	name, pos := d.curToken.Literal, d.curToken.Position
	if len([]byte(name)) > d.limits.MaxStringBytes || len([]byte(name)) > d.limits.MaxIdentifierBytes {
		return d.newDecodeError(pos, "type name length exceeds configured limit")
	}
	if d.declared[name] {
		return d.newTaggedError(pos, ErrDuplicateDeclaration, "duplicate declaration: %s", name)
	}
	if isReservedTypeName(name) {
		return d.newTaggedError(pos, ErrUnknownType, "type declaration cannot shadow builtin type %q", name)
	}
	d.declared[name] = true
	if !d.expectPeek(token.ASSIGN) {
		return d.allErrors()
	}
	if !d.advanceTypeStart() {
		return d.allErrors()
	}
	typ, err := d.parseTypeExpression()
	if err != nil {
		return err
	}
	if typ.kind != TypeOptional && invalidOptionalNested(typ) {
		return d.newTaggedError(pos, ErrInvalidOptional, "optional is only valid as the effective outer type of a struct field")
	}
	var named *Type
	var alias *Type
	if typ.kind == TypeUnion {
		// A right side containing `|` defines a named general union, which
		// is a distinct descriptor from an alias over the same branches.
		branches := flattenUnionBranches(typ.branches)
		if len(branches) > d.limits.MaxUnionBranches {
			return d.newDecodeError(pos, "union branch limit exceeded")
		}
		seen := make(map[string]bool, len(branches))
		for _, branch := range branches {
			if seen[branch.Identity()] {
				return d.newTaggedError(pos, ErrDuplicateBranch, "duplicate union branch %s in type %s", branch.String(), name)
			}
			seen[branch.Identity()] = true
		}
		named = &Type{kind: TypeUnion, name: name, branches: append([]*Type(nil), branches...), identity: "union:" + name}
	} else {
		alias = namedType(TypeAlias, name, typ)
		named = alias
	}
	d.typeRegistry[name] = named
	d.addDeclaration(&Declaration{kind: DeclarationType, name: name, span: SourceSpan{Start: pos, End: d.curToken.Position}, alias: alias, declaredType: typ, inferredType: named, dependencies: typeDependencies(typ)})
	return nil
}

func flattenUnionBranches(branches []*Type) []*Type {
	result := make([]*Type, 0, len(branches))
	for _, branch := range branches {
		if branch != nil && branch.kind == TypeUnion && branch.name == "" {
			result = append(result, flattenUnionBranches(branch.branches)...)
			continue
		}
		result = append(result, branch)
	}
	return result
}

func isReservedTypeName(name string) bool {
	return BuiltinType(name) != nil || name == "array" || name == "map" || name == "tuple" || name == "optional"
}

func typeDependencies(typ *Type) []string {
	seen := make(map[string]bool)
	var result []string
	var visit func(*Type)
	visit = func(current *Type) {
		if current == nil {
			return
		}
		if (current.kind == TypeAlias || current.kind == TypeStruct || current.kind == TypeEnum || current.kind == TypeUnion) && current.name != "" && !seen[current.name] {
			seen[current.name] = true
			result = append(result, current.name)
		}
		for _, arg := range current.args {
			visit(arg)
		}
		for _, branch := range current.branches {
			visit(branch)
		}
	}
	visit(typ)
	return result
}

func (d *decoder) parseEnumDeclaration() error {
	d.declarations++
	if d.declarations > d.limits.MaxDeclarations {
		return d.newDecodeError(d.curToken.Position, "declaration limit exceeded")
	}
	if !d.expectPeek(token.IDENT) {
		return d.allErrors()
	}
	name, pos := d.curToken.Literal, d.curToken.Position
	if len([]byte(name)) > d.limits.MaxStringBytes || len([]byte(name)) > d.limits.MaxIdentifierBytes {
		return d.newDecodeError(pos, "enum name length exceeds configured limit")
	}
	if d.declared[name] {
		return d.newTaggedError(pos, ErrDuplicateDeclaration, "duplicate declaration: %s", name)
	}
	if isReservedTypeName(name) {
		return d.newDecodeError(pos, "enum name %q conflicts with builtin type", name)
	}
	d.declared[name] = true
	if !d.expectPeek(token.COLON) || !d.advanceTypeStart() {
		return d.allErrors()
	}
	backing, err := d.parseTypeExpression()
	if err != nil {
		return err
	}
	if !isEnumBacking(backing) {
		return d.newDecodeError(pos, "invalid enum backing type %s", backing)
	}
	if !d.expectPeek(token.LBRACE) {
		return d.allErrors()
	}
	d.nextToken()
	definition := &enumDefinition{name: name, backing: backing}
	if d.curToken.Type == token.RBRACE {
		return d.finishEnum(name, pos, definition)
	}
	for {
		if d.curToken.Type != token.IDENT {
			return d.newDecodeError(d.curToken.Position, "expected enum member name, got %s", d.curToken.Type)
		}
		memberName, memberPos := d.curToken.Literal, d.curToken.Position
		if len([]byte(memberName)) > d.limits.MaxStringBytes || len([]byte(memberName)) > d.limits.MaxIdentifierBytes {
			return d.newDecodeError(memberPos, "enum member name length exceeds configured limit")
		}
		if len(definition.members) >= d.limits.MaxEnumMembers {
			return d.newDecodeError(memberPos, "enum member limit exceeded")
		}
		for _, member := range definition.members {
			if member.name == memberName {
				return d.newTaggedError(memberPos, ErrDuplicateEnumMember, "duplicate enum member %q", memberName)
			}
		}
		if !d.expectPeek(token.ASSIGN) {
			return d.allErrors()
		}
		d.nextToken()
		if d.curToken.Type != token.STRING && d.curToken.Type != token.NUMBER {
			return d.newDecodeError(d.curToken.Position, "enum member requires a string or number literal")
		}
		value, err := d.parseValue()
		if err != nil {
			return err
		}
		if err := d.validateValue(value, backing); err != nil {
			return err
		}
		for _, member := range definition.members {
			if equalPositionedValue(value, member.value) {
				return d.newTaggedError(memberPos, ErrDuplicateEnumMember, "duplicate enum value in %q", name)
			}
		}
		definition.members = append(definition.members, enumMember{name: memberName, value: value, pos: memberPos})
		if d.peekIs(token.SEMICOLON) {
			d.nextToken()
		}
		if d.peekIs(token.RBRACE) {
			d.nextToken()
			break
		}
		if d.curToken.Type == token.RBRACE {
			break
		}
		if d.peekIs(token.COMMA) {
			return d.newDecodeError(d.peekToken.Position, "enum members require semicolon terminators")
		}
		if !d.advanceTypeStart() {
			return d.allErrors()
		}
	}
	return d.finishEnum(name, pos, definition)
}

func (d *decoder) finishEnum(name string, pos token.Position, definition *enumDefinition) error {
	d.typeRegistry[name] = namedType(TypeEnum, name, definition.backing)
	d.typeRegistry[name].enum = definition
	d.addDeclaration(&Declaration{kind: DeclarationEnum, name: name, span: SourceSpan{Start: pos, End: d.curToken.Position}, enum: definition, declaredType: definition.backing, inferredType: d.typeRegistry[name]})
	return nil
}

func isEnumBacking(typ *Type) bool {
	if typ == nil {
		return false
	}
	switch typ.kind {
	case TypeString, TypeInt8, TypeInt16, TypeInt32, TypeInt64, TypeUint8, TypeUint16, TypeUint32, TypeUint64:
		return true
	}
	return false
}
