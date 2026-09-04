package tlps

import "github.com/nathansandev/tlps/go/token"

func (d *decoder) addDeclaration(record *Declaration) {
	record.index = len(d.declarationRecords)
	d.declarationRecords = append(d.declarationRecords, record)
}

func (d *decoder) addConstDeclaration(name string, pos token.Position, declared, inferred *Type, value *valueNode, refPos token.Position) {
	d.addDeclaration(&Declaration{kind: DeclarationConst, name: name, span: SourceSpan{Start: pos, End: tokenEndPosition(d.curToken)}, declaredType: declared, inferredType: inferred, value: value, refPos: refPos})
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
	if len([]byte(name)) > d.limits.MaxIdentifierBytes {
		return d.newDecodeError(pos, "type name length exceeds configured limit")
	}
	if d.declared[name] {
		err := d.newTaggedError(pos, ErrDuplicateDeclaration, "duplicate declaration: %s", name)
		return d.addRelated(err, d.declaredPositions[name], "first declaration")
	}
	if isReservedTypeName(name) {
		return d.newTaggedError(pos, ErrUnknownType, "type declaration cannot use a built-in type name %q", name)
	}
	d.declared[name] = true
	d.declaredPositions[name] = pos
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
		return d.newTaggedError(pos, ErrInvalidOptional, "optional may only be the outermost type of a struct field")
	}
	var named *Type
	var alias *Type
	if typ.kind == TypeUnion && typ.name == "" {
		// A right side containing `|` defines a named general union, which
		// is a distinct type description from an alias over the same branches.
		branches := flattenUnionBranches(typ.branches)
		if len(branches) > d.limits.MaxUnionBranches {
			return d.newDecodeError(pos, "union branch limit exceeded")
		}
		seen := make(map[string]bool, len(branches))
		for _, candidate := range unionCandidates(typ) {
			if seen[candidate.typ.Identity()] {
				return d.newTaggedError(pos, ErrDuplicateBranch, "duplicate union branch %s in type %s", candidate.typ.String(), name)
			}
			seen[candidate.typ.Identity()] = true
		}
		named = unionType(branches, name)
		if err := d.validateUnionShape(named); err != nil {
			return err
		}
	} else {
		alias = namedType(TypeAlias, name, typ)
		named = alias
	}
	d.typeRegistry[name] = named
	d.addDeclaration(&Declaration{kind: DeclarationType, name: name, span: SourceSpan{Start: pos, End: tokenEndPosition(d.curToken)}, alias: alias, declaredType: typ, inferredType: named, dependencies: typeDependencies(typ)})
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
	if len([]byte(name)) > d.limits.MaxIdentifierBytes {
		return d.newDecodeError(pos, "enum name length exceeds configured limit")
	}
	if d.declared[name] {
		err := d.newTaggedError(pos, ErrDuplicateDeclaration, "duplicate declaration: %s", name)
		return d.addRelated(err, d.declaredPositions[name], "first declaration")
	}
	if isReservedTypeName(name) {
		return d.newDecodeError(pos, "enum name %q conflicts with a built-in type", name)
	}
	d.declared[name] = true
	d.declaredPositions[name] = pos
	if !d.expectPeek(token.COLON) || !d.advanceTypeStart() {
		return d.allErrors()
	}
	underlying, err := d.parseTypeExpression()
	if err != nil {
		return err
	}
	if !isEnumUnderlying(underlying) {
		return d.newDecodeError(pos, "invalid enum underlying type %s", underlying)
	}
	if !d.expectPeek(token.LBRACE) {
		return d.allErrors()
	}
	d.nextToken()
	definition := &enumDefinition{name: name, underlying: underlying}
	if d.curToken.Type == token.RBRACE {
		return d.finishEnum(name, pos, definition)
	}
	for {
		if d.curToken.Type != token.IDENT {
			return d.newDecodeError(d.curToken.Position, "expected enum member name, got %s", d.curToken.Type)
		}
		memberName, memberPos := d.curToken.Literal, d.curToken.Position
		if len([]byte(memberName)) > d.limits.MaxIdentifierBytes {
			return d.newDecodeError(memberPos, "enum member name length exceeds configured limit")
		}
		if len(definition.members) >= d.limits.MaxEnumMembers {
			return d.newDecodeError(memberPos, "enum member limit exceeded")
		}
		if d.totalEnumMembers >= d.limits.MaxTotalEnumMembers {
			return d.newDecodeError(memberPos, "total enum member limit exceeded")
		}
		for _, member := range definition.members {
			if member.name == memberName {
				err := d.newTaggedError(memberPos, ErrDuplicateEnumMember, "duplicate enum member %q", memberName)
				return d.addRelated(err, member.pos, "first enum member")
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
		if err := d.validateValue(value, underlying); err != nil {
			return err
		}
		for _, member := range definition.members {
			if equalValueNodes(value, member.value) {
				err := d.newTaggedError(memberPos, ErrDuplicateEnumMember, "duplicate enum value in %q", name)
				return d.addRelated(err, member.pos, "first enum value")
			}
		}
		definition.members = append(definition.members, enumMember{name: memberName, value: value, pos: memberPos})
		d.totalEnumMembers++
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
	d.typeRegistry[name] = namedType(TypeEnum, name, definition.underlying)
	d.typeRegistry[name].enum = definition
	d.addDeclaration(&Declaration{kind: DeclarationEnum, name: name, span: SourceSpan{Start: pos, End: tokenEndPosition(d.curToken)}, enum: definition, declaredType: definition.underlying, inferredType: d.typeRegistry[name]})
	return nil
}

func isEnumUnderlying(typ *Type) bool {
	if typ == nil {
		return false
	}
	switch typ.kind {
	case TypeString, TypeInt8, TypeInt16, TypeInt32, TypeInt64, TypeUint8, TypeUint16, TypeUint32, TypeUint64:
		return true
	}
	return false
}
