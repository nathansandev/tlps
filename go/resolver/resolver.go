package resolver

import (
	"fmt"
	"strings"
	"unicode/utf8"

	"github.com/nathansandev/tlps/go/ast"
	"github.com/nathansandev/tlps/go/lexer"
)

type resolver struct {
	source []byte
	limits Limits
	result *Result
	declCount int

	symbols map[string]string
	symbolSpans map[string]lexer.Span
	values  map[string]*Value
	types   map[string]*TypeRecord

	valueCount int
	depth      int
	validation int
	unionWork  int
	refWork    int
	typeNodes  int
	typeDepth  int
	totalStructFields int
	totalEnumMembers  int
	totalUnionBranches int
	totalArrayEntries int
	totalMapEntries   int

	current *Declaration
	nextDeclarationSpan lexer.Span
	diagnosticsTruncated bool
}

// Resolve resolves one unresolved AST document. A successful result contains
// only resolver-owned DTOs. When resolution fails, the result still carries
// all diagnostics collected before the first fatal semantic boundary.
func Resolve(doc *ast.Document, limits Limits) (*Result, error) {
	if doc == nil {
		return nil, fmt.Errorf("resolver: nil AST document")
	}
	r := &resolver{
		source:  doc.Source,
		limits:  normalizeLimits(limits),
		result:  &Result{Values: make(map[string]*Value), Types: make(map[string]*TypeRecord)},
		declCount: len(doc.Declarations),
		symbols: make(map[string]string),
		symbolSpans: make(map[string]lexer.Span),
		values:  make(map[string]*Value),
		types:   make(map[string]*TypeRecord),
	}
	for name, typ := range builtinTypes() {
		r.types[name] = typ
		r.result.Types[name] = typ
	}
	if doc.HasErrors {
		for _, d := range doc.Diagnostics {
			phase := PhaseSyntax
			if d.Phase != "" {
				phase = Phase(d.Phase)
			}
			r.addWithMetadata(DiagMalformed, phase, d.Span, "", d.Code, d.Origin, d.Message)
		}
		if len(doc.Diagnostics) == 0 {
			r.add(DiagMalformed, PhaseSyntax, lexer.Span{}, "", "AST contains malformed syntax")
		}
		return r.result, r.err()
	}
	for i, decl := range doc.Declarations {
		if decl == nil {
			r.add(DiagMalformed, PhaseSyntax, lexer.Span{}, "", "nil declaration")
			continue
		}
		if len(r.result.Declarations) >= r.limits.MaxDeclarations {
			r.add(DiagLimit, PhaseResolution, decl.Span, "", "declaration limit exceeded")
			break
		}
		r.nextDeclarationSpan = lexer.Span{}
		if i+1 < len(doc.Declarations) && doc.Declarations[i+1] != nil {
			r.nextDeclarationSpan = doc.Declarations[i+1].Span
		}
		if err := r.declaration(i, decl); err != nil {
			// A declaration that produced a diagnostic is never published by the
			// root pipeline. Continue with later declarations so independent
			// failures remain observable, while the cap bounds accumulation.
			r.current = nil
			continue
		}
	}
	if len(r.result.Diagnostics) != 0 {
		return r.result, r.err()
	}
	return r.result, nil
}

func builtinTypes() map[string]*TypeRecord {
	names := []TypeKind{TypeAny, TypeNull, TypeBool, TypeString, TypeNumber,
		TypeInt8, TypeInt16, TypeInt32, TypeInt64, TypeUint8, TypeUint16,
		TypeUint32, TypeUint64, TypeFloat32, TypeFloat64}
	result := make(map[string]*TypeRecord, len(names))
	for _, kind := range names {
		result[string(kind)] = &TypeRecord{Kind: kind, Identity: string(kind)}
	}
	return result
}

func (r *resolver) err() error {
	copyDiags := append([]Diagnostic(nil), r.result.Diagnostics...)
	return &DiagnosticsError{Diagnostics: copyDiags}
}

func (r *resolver) add(kind DiagnosticKind, phase Phase, span lexer.Span, path, format string, args ...any) {
	r.addWithMetadata(kind, phase, span, path, "", "resolver", fmt.Sprintf(format, args...))
}

func (r *resolver) addWithMetadata(kind DiagnosticKind, phase Phase, span lexer.Span, path, code, origin, message string) {
	if kind == DiagDiagnosticTruncated || code == diagnosticTruncatedCode {
		if r.diagnosticsTruncated {
			return
		}
		if len(r.result.Diagnostics) >= r.limits.MaxDiagnostics {
			r.addTruncation(span, phase)
			return
		}
		if code == "" {
			code = diagnosticTruncatedCode
		}
		r.result.Diagnostics = append(r.result.Diagnostics, Diagnostic{
			Kind:     DiagDiagnosticTruncated,
			Phase:    phase,
			Severity: SeverityError,
			Message:  message,
			Span:     span,
			Pos:      r.position(span.Start),
			Path:     path,
			Code:     code,
			Origin:   origin,
		})
		r.diagnosticsTruncated = true
		return
	}
	if len(r.result.Diagnostics) >= r.limits.MaxDiagnostics {
		r.addTruncation(span, phase)
		return
	}
	d := Diagnostic{Kind: kind, Phase: phase, Severity: SeverityError,
		Message: message, Span: span, Pos: r.position(span.Start), Path: path, Code: code, Origin: origin}
	r.result.Diagnostics = append(r.result.Diagnostics, d)
}

const diagnosticTruncatedCode = "TLPS9001"

func (r *resolver) addTruncation(span lexer.Span, phase Phase) {
	if r.diagnosticsTruncated {
		return
	}
	r.diagnosticsTruncated = true
	r.result.Diagnostics = append(r.result.Diagnostics, Diagnostic{
		Kind:     DiagDiagnosticTruncated,
		Phase:    phase,
		Severity: SeverityError,
		Message:  "diagnostic limit reached; further diagnostics suppressed",
		Span:     span,
		Pos:      r.position(span.Start),
		Code:     "TLPS9001",
		Origin:   "resolver",
	})
}

func (r *resolver) addRelated(d *Diagnostic, span lexer.Span, label string) {
	if d == nil || len(d.Related) >= r.limits.MaxRelatedSpans {
		return
	}
	d.Related = append(d.Related, RelatedSpan{Span: span, Pos: r.position(span.Start), Label: label})
}

func (r *resolver) ensureTypeNodes(span lexer.Span, count int) error {
	if count > r.limits.MaxTypeNodes-r.typeNodes {
		return r.problem(DiagLimit, PhaseResolution, span, "", "type node limit exceeded")
	}
	return nil
}

func (r *resolver) newDiagnostic(kind DiagnosticKind, phase Phase, span lexer.Span, path, format string, args ...any) *Diagnostic {
	if len(r.result.Diagnostics) >= r.limits.MaxDiagnostics {
		r.addTruncation(span, phase)
		return nil
	}
	d := Diagnostic{Kind: kind, Phase: phase, Severity: SeverityError,
		Message: fmt.Sprintf(format, args...), Span: span, Pos: r.position(span.Start), Path: path, Origin: "resolver"}
	r.result.Diagnostics = append(r.result.Diagnostics, d)
	return &r.result.Diagnostics[len(r.result.Diagnostics)-1]
}

func (r *resolver) problem(kind DiagnosticKind, phase Phase, span lexer.Span, path, format string, args ...any) error {
	r.add(kind, phase, span, path, format, args...)
	return r.err()
}

func (r *resolver) repositionLast(span lexer.Span) {
	if r == nil || r.result == nil || len(r.result.Diagnostics) == 0 {
		return
	}
	last := &r.result.Diagnostics[len(r.result.Diagnostics)-1]
	// Only nested type-mismatch diagnostics are attributed to the parent
	// container opening delimiter (shared fixture expectation on '[' / '{').
	// Numeric-range, unknown-field, unknown-name, unknown-reference, missing
	// field, limit, and similar child errors must retain the child span.
	// String element type-mismatches keep their content-byte anchor so
	// array-index path fixtures stay on the offending literal, not '['.
	if last.Kind != DiagTypeMismatch || r.stringContentTypeMismatch(last.Span) {
		return
	}
	last.Span = span
	last.Pos = r.position(span.Start)
}

// stringContentTypeMismatch reports whether span already points at the first
// content byte of a quoted string (previous source byte is the opening quote).
func (r *resolver) stringContentTypeMismatch(span lexer.Span) bool {
	if r == nil || span.Start <= 0 || span.Start > len(r.source) {
		return false
	}
	return r.source[span.Start-1] == '"'
}

func (r *resolver) position(offset int) lexer.Position {
	if offset < 0 {
		offset = 0
	}
	if offset > len(r.source) {
		offset = len(r.source)
	}
	pos := lexer.Position{Line: 1, Column: 1, Offset: offset}
	for i := 0; i < offset; {
		if r.source[i] == '\n' {
			pos.Line++
			pos.Column = 1
			i++
			continue
		}
		if r.source[i] >= 0x80 {
			_, size := utf8.DecodeRune(r.source[i:])
			if size > 1 && i+size <= offset {
				i += size
				pos.Column++
				continue
			}
		}
		i++
		pos.Column++
	}
	return pos
}

func (r *resolver) declaration(index int, d *ast.Declaration) error {
	if d.Err != "" {
		return r.problem(DiagMalformed, PhaseSyntax, d.Span, "", d.Err)
	}
	if d.Name != "" && len([]byte(d.Name)) > r.limits.MaxIdentifierBytes {
		return r.problem(DiagLimit, PhaseResolution, d.NameSpan, "", "identifier length exceeds configured limit")
	}
	record := &Declaration{Index: index, Name: d.Name, Span: d.Span, NameSpan: d.NameSpan}
	r.result.Declarations = append(r.result.Declarations, record)
	r.current = record
	switch d.Kind {
	case ast.DeclType:
		record.Kind = "type"
		if err := r.reserve(d.Name, "type", d.NameSpan); err != nil { return err }
		typ, err := r.resolveTypeExpr(d.Alias, "")
		if err != nil { return err }
		declared := typ
		if typ.Kind == TypeUnion && typ.Name == "" {
			branches := flattenBranches(typ)
			if len(branches) > r.limits.MaxUnionBranches { return r.problem(DiagLimit, PhaseResolution, d.Span, "", "union branch limit exceeded") }
			typ = &TypeRecord{Kind: TypeUnion, Name: d.Name, Identity: "union:" + d.Name, Branches: branches}
			if err := r.validateUnionShape(typ, d.Span); err != nil { return err }
		} else {
			typ = &TypeRecord{Kind: TypeAlias, Name: d.Name, Identity: "alias:" + d.Name, Underlying: typ, Alias: typ, RequiresDiscriminator: requiresDiscriminator(typ)}
		}
		r.types[d.Name], r.result.Types[d.Name] = typ, typ
		record.Alias, record.DeclaredType, record.InferredType = typ, declared, typ
		record.Dependencies = typeDependencies(declared)
	case ast.DeclStruct:
		record.Kind = "struct"
		if err := r.reserve(d.Name, "struct", d.NameSpan); err != nil { return err }
		if len(d.Fields) > r.limits.MaxStructFields {
			span := d.Span
			if field := d.Fields[r.limits.MaxStructFields]; field != nil {
				span = firstNonEmptySpan(field.NameSpan, field.Span, d.Span)
			}
			return r.problem(DiagLimit, PhaseResolution, span, "/types/"+pathSegment(d.Name), "struct field limit exceeded")
		}
		structDef := &StructRecord{Name: d.Name, Span: d.Span}
		typ := &TypeRecord{Kind: TypeStruct, Name: d.Name, Identity: "struct:" + d.Name, Struct: structDef}
		r.types[d.Name], r.result.Types[d.Name] = typ, typ
		record.Struct, record.InferredType = structDef, typ
		for _, field := range d.Fields {
			if err := r.structField(typ, structDef, field); err != nil { return err }
		}
	case ast.DeclEnum:
		record.Kind = "enum"
		if err := r.reserve(d.Name, "enum", d.NameSpan); err != nil { return err }
		if len(d.EnumMembers) > r.limits.MaxEnumMembers {
			span := d.Span
			if member := d.EnumMembers[r.limits.MaxEnumMembers]; member != nil {
				span = firstNonEmptySpan(member.NameSpan, member.Span, d.Span)
			}
			return r.problem(DiagLimit, PhaseResolution, span, "/types/"+pathSegment(d.Name), "enum member limit exceeded")
		}
		underlying, err := r.resolveTypeExpr(d.EnumBase, "")
		if err != nil { return err }
		if !isEnumUnderlying(underlying) { return r.problem(DiagInvalidEnum, PhaseValidation, d.NameSpan, "", "invalid enum underlying type %s", typeString(underlying)) }
		enumDef := &EnumRecord{Name: d.Name, Span: d.Span, Underlying: underlying}
		typ := &TypeRecord{Kind: TypeEnum, Name: d.Name, Identity: "enum:" + d.Name, Underlying: underlying, Enum: enumDef}
		r.types[d.Name], r.result.Types[d.Name] = typ, typ
		record.Enum, record.DeclaredType, record.InferredType = enumDef, underlying, typ
		r.totalEnumMembers += len(d.EnumMembers)
		if r.totalEnumMembers > r.limits.MaxTotalEnumMembers { return r.problem(DiagLimit, PhaseResolution, d.Span, "/types/"+pathSegment(d.Name), "total enum member limit exceeded") }
		for _, member := range d.EnumMembers {
			if err := r.enumMember(typ, enumDef, member); err != nil { return err }
		}
	case ast.DeclConst:
		record.Kind = "const"
		if err := r.reserve(d.Name, "const", d.NameSpan); err != nil { return err }
		var declared *TypeRecord
		var err error
		if d.HasExplicitType { declared, err = r.resolveTypeExpr(d.Type, "") }
		if err != nil { return err }
		if declared != nil && effectiveOptional(declared) { return r.problem(DiagInvalidOptional, PhaseValidation, d.NameSpan, "", "optional type is only valid for struct fields") }
		if declared != nil && invalidOptionalNested(declared) { return r.problem(DiagInvalidOptional, PhaseValidation, d.NameSpan, "", "optional may only be the outermost type of a struct field") }
		record.DeclaredType = declared
		// Const-relative diagnostic paths (name, name/0, name/key). Document
		// publication adds the /values/ root in the materializer.
		value, err := r.resolveValue(d.Value, declared, pathSegment(d.Name))
		if err != nil { return err }
		record.Value, record.InferredType = value, value.Type
		if declared != nil { record.InferredType = value.Type }
		if value != nil && value.Reference != "" { record.ReferencePos = value.Pos }
		r.values[d.Name], r.result.Values[d.Name] = value, value
		r.result.Names = append(r.result.Names, d.Name)
	case ast.DeclDefault:
		record.Kind = "default"
		record.Dependencies = []string{d.Name}
		if index != r.declCount-1 {
			span := d.Span
			if !r.nextDeclarationSpan.Empty() {
				span = r.nextDeclarationSpan
			}
			return r.problem(DiagDefaultNotFinal, PhaseResolution, span, "", "default declaration must be final")
		}
		if _, ok := r.values[d.Name]; !ok { return r.problem(DiagDefaultTarget, PhaseResolution, d.NameSpan, "", "default target %q must refer to an earlier const", d.Name) }
		r.result.DefaultName, r.result.Default = d.Name, cloneValue(r.values[d.Name])
	case ast.DeclError:
		return r.problem(DiagMalformed, PhaseSyntax, d.Span, "", "malformed declaration")
	default:
		return r.problem(DiagMalformed, PhaseSyntax, d.Span, "", "unknown declaration kind")
	}
	return nil
}

func (r *resolver) reserve(name, kind string, span lexer.Span) error {
	if isReservedName(name) {
		if kind == "type" {
			return r.problem(DiagUnknownType, PhaseResolution, span, "", "type declaration cannot use a built-in type name %q", name)
		}
		return r.problem(DiagReservedName, PhaseResolution, span, "", "%s name %q conflicts with a built-in type", kind, name)
	}
	if old, ok := r.symbols[name]; ok {
		if old == "struct" && kind == "const" {
			d := r.newDiagnostic(DiagNameConflict, PhaseResolution, span, "", "const name '%s' conflicts with existing struct definition", name)
			r.addRelated(d, r.symbolSpans[name], "first declaration")
			return r.err()
		}
		if old == "const" && kind == "struct" {
			d := r.newDiagnostic(DiagNameConflict, PhaseResolution, span, "", "struct name '%s' conflicts with existing const", name)
			r.addRelated(d, r.symbolSpans[name], "first declaration")
			return r.err()
		}
		d := r.newDiagnostic(DiagDuplicateDeclaration, PhaseResolution, span, "", "duplicate %s declaration %q, already declared as %s", kind, name, old)
		r.addRelated(d, r.symbolSpans[name], "first declaration")
		return r.err()
	}
	r.symbols[name] = kind
	r.symbolSpans[name] = span
	return nil
}

func isReservedName(name string) bool {
	if _, ok := builtinTypes()[name]; ok { return true }
	switch name { case "array", "map", "tuple", "optional": return true }
	return false
}

func (r *resolver) structField(structType *TypeRecord, def *StructRecord, f *ast.StructField) error {
	if f == nil { return r.problem(DiagMalformed, PhaseSyntax, def.Span, "", "nil struct field") }
	if f.Err != "" { return r.problem(DiagMalformed, PhaseSyntax, f.Span, "", f.Err) }
	fieldPath := "/types/" + pathSegment(def.Name) + "/fields/" + pathSegment(f.Name)
	if len([]byte(f.Name)) > r.limits.MaxIdentifierBytes { return r.problem(DiagLimit, PhaseResolution, f.NameSpan, fieldPath, "struct field name length exceeds configured limit") }
	for _, prior := range def.Fields { if prior.Name == f.Name { return r.problem(DiagDuplicateField, PhaseResolution, f.NameSpan, fieldPath, "duplicate field %q in struct %s", f.Name, def.Name) } }
	if len(def.Fields) >= r.limits.MaxStructFields { return r.problem(DiagLimit, PhaseResolution, f.Span, fieldPath, "struct field limit exceeded") }
	r.totalStructFields++
	if r.totalStructFields > r.limits.MaxTotalStructFields { return r.problem(DiagLimit, PhaseResolution, f.Span, fieldPath, "total struct field limit exceeded") }
	var typ *TypeRecord
	var err error
	if f.HasExplicitType { typ, err = r.resolveTypeExpr(f.Type, def.Name); if err != nil { return err } }
	if typ != nil && invalidOptionalNested(typ) { return r.problem(DiagInvalidOptional, PhaseValidation, f.NameSpan, fieldPath, "optional may only be the outermost type of a struct field") }
	if f.Default != nil && typ != nil && effectiveOptional(typ) { return r.problem(DiagInvalidOptionalDefault, PhaseValidation, f.NameSpan, fieldPath, "optional field %q cannot have a default", f.Name) }
	var value *Value
	if f.Default != nil {
		value, err = r.resolveValue(f.Default, typ, "/types/"+pathSegment(def.Name)+"/fields/"+pathSegment(f.Name)); if err != nil { return err }
		if typ == nil { typ = value.Type }
	} else if typ == nil {
		return r.problem(DiagTypeMismatch, PhaseValidation, f.NameSpan, "", "struct field %q must have a type or default", f.Name)
	}
	if typ != nil && unguardedSelfReference(typ, def.Name) { return r.problem(DiagUnguardedRecursion, PhaseValidation, f.NameSpan, fieldPath, "unguarded self-reference to struct %s in field %q", def.Name, f.Name) }
	if typ != nil && containsStructType(typ, def.Name) { typ.Recursive, typ.GuardedRecursion = true, true }
	field := &FieldRecord{Name: f.Name, Span: f.Span, NameSpan: f.NameSpan, Type: typ, Default: value, Required: value == nil && !effectiveOptional(typ), Optional: effectiveOptional(typ), HasDefault: value != nil, ExplicitType: f.HasExplicitType}
	def.Fields = append(def.Fields, field)
	return nil
}

func (r *resolver) enumMember(typ *TypeRecord, def *EnumRecord, m *ast.EnumMember) error {
	if m == nil || m.Value == nil { return r.problem(DiagMalformed, PhaseSyntax, def.Span, "", "enum member has no value") }
	memberPath := "/types/" + pathSegment(def.Name) + "/members/" + pathSegment(m.Name)
	if len([]byte(m.Name)) > r.limits.MaxIdentifierBytes { return r.problem(DiagLimit, PhaseResolution, m.NameSpan, memberPath, "enum member name length exceeds configured limit") }
	for _, old := range def.Members {
		if old.Name == m.Name { return r.problem(DiagDuplicateEnumMember, PhaseValidation, m.NameSpan, memberPath, "duplicate enum member %q", m.Name) }
	}
	value, err := r.resolveValue(m.Value, def.Underlying, "/types/"+pathSegment(def.Name)+"/members/"+pathSegment(m.Name)); if err != nil { return err }
	for _, old := range def.Members {
		equal, compareErr := equalValuesWithLimits(old.Value, value, r.limits)
		if compareErr != nil {
			return r.problem(DiagLimit, PhaseValidation, m.NameSpan, memberPath, "number comparison limit exceeded")
		}
		if equal { return r.problem(DiagInvalidEnum, PhaseValidation, m.NameSpan, memberPath, "duplicate enum value in %s", def.Name) }
	}
	def.Members = append(def.Members, &EnumMemberRecord{Name: m.Name, Span: m.Span, NameSpan: m.NameSpan, Value: value})
	_ = typ
	return nil
}

func (r *resolver) resolveTypeExpr(expr *ast.TypeExpr, self string) (*TypeRecord, error) {
	if expr == nil { return nil, r.problem(DiagUnknownType, PhaseResolution, lexer.Span{}, "", "missing type expression") }
	if expr.Err != "" || expr.Kind == ast.TypeError { return nil, r.problem(DiagMalformed, PhaseSyntax, expr.Span, "", firstNonEmpty(expr.Err, "malformed type expression")) }
	r.typeNodes++
	if r.typeNodes > r.limits.MaxTypeNodes { return nil, r.problem(DiagLimit, PhaseResolution, expr.Span, "", "type node limit exceeded") }
	r.typeDepth++
	if r.typeDepth > r.limits.MaxTypeDepth { r.typeDepth--; return nil, r.problem(DiagTypeDepthLimit, PhaseResolution, expr.Span, "", "maximum type expression depth exceeded") }
	defer func() { r.typeDepth-- }()
	if expr.Kind == ast.TypeUnion {
		if len(expr.Branches) > r.limits.MaxUnionBranches {
			span := expr.Span
			if branch := expr.Branches[r.limits.MaxUnionBranches]; branch != nil {
				span = branch.Span
			}
			return nil, r.problem(DiagLimit, PhaseResolution, span, "", "union branch limit exceeded")
		}
		if err := r.ensureTypeNodes(expr.Span, len(expr.Branches)); err != nil {
			return nil, err
		}
		branches := make([]*TypeRecord, 0, len(expr.Branches))
		for _, branch := range expr.Branches {
			typ, err := r.resolveTypeExpr(branch, self)
			if err != nil { return nil, err }
			branches = append(branches, flattenBranches(typ)...)
			if len(branches) > r.limits.MaxUnionBranches {
				span := expr.Span
				if branch != nil && !branch.Span.Empty() {
					span = branch.Span
				}
				return nil, r.problem(DiagLimit, PhaseResolution, span, "", "union branch limit exceeded")
			}
		}
		if len(branches) < 2 { return branches[0], nil }
		r.totalUnionBranches += len(branches)
		if r.totalUnionBranches > r.limits.MaxTotalUnionBranches { return nil, r.problem(DiagLimit, PhaseResolution, expr.Span, "", "total union branch limit exceeded") }
		seen := map[string]bool{}
		for _, branch := range branches {
			if seen[branch.Identity] {
				span := branchSpan(expr)
				if r.current != nil && r.current.Kind == "type" && !r.current.NameSpan.Empty() {
					span = r.current.NameSpan
				}
				return nil, r.problem(DiagDuplicateBranch, PhaseValidation, span, "", "duplicate union branch %s", typeString(branch))
			}
			seen[branch.Identity] = true
		}
		typ := &TypeRecord{Kind: TypeUnion, Identity: "union:["+joinTypeIdentities(branches)+"]", Branches: branches}
		if err := r.validateUnionShape(typ, expr.Span); err != nil { return nil, err }
		return typ, nil
	}
	if expr.Kind == ast.TypeConstructor {
		if expr.Name != "array" && expr.Name != "map" && expr.Name != "tuple" && expr.Name != "optional" { return nil, r.problem(DiagUnknownType, PhaseResolution, expr.NameSpan, "", "type constructor %q is not portable", expr.Name) }
		if len(expr.Args) == 0 || (expr.Name != "tuple" && len(expr.Args) != 1) || (expr.Name == "tuple" && len(expr.Args) < 1) {
			aritySpan := closingSpan(expr.Span)
			if expr.Name == "tuple" {
				return nil, r.problem(DiagTypeArity, PhaseResolution, aritySpan, "", "tuple requires at least one type argument")
			}
			if len(expr.Args) == 0 {
				return nil, r.problem(DiagTypeArity, PhaseResolution, aritySpan, "", "%s requires exactly one type argument", expr.Name)
			}
			return nil, r.problem(DiagTypeArity, PhaseResolution, aritySpan, "", "%s accepts exactly one type argument", expr.Name)
		}
		if err := r.ensureTypeNodes(expr.Span, len(expr.Args)); err != nil { return nil, err }
		args := make([]*TypeRecord, len(expr.Args))
		for i, arg := range expr.Args { var err error; args[i], err = r.resolveTypeExpr(arg, self); if err != nil { return nil, err } }
		if expr.Name == "optional" && effectiveOptional(args[0]) {
			span := expr.Span
			if len(expr.Args) > 0 && expr.Args[0] != nil {
				span = closingSpan(expr.Args[0].Span)
			}
			return nil, r.problem(DiagInvalidOptional, PhaseValidation, span, "", "optional cannot contain optional")
		}
		return compositeType(TypeKind(expr.Name), args), nil
	}
	name := expr.Name
	if name == "" { return nil, r.problem(DiagUnknownType, PhaseResolution, expr.Span, "", "missing type name") }
	if typ := r.types[name]; typ != nil { return typ, nil }
	_ = self
	return nil, r.problem(DiagUnknownType, PhaseResolution, expr.NameSpan, "", "unknown type %q", name)
}

func compositeType(kind TypeKind, args []*TypeRecord) *TypeRecord {
	parts := make([]string, len(args)); for i, arg := range args { parts[i] = arg.Identity }
	return &TypeRecord{Kind: kind, Args: append([]*TypeRecord(nil), args...), Identity: string(kind)+"<"+strings.Join(parts, ",")+">"}
}

func flattenBranches(typ *TypeRecord) []*TypeRecord {
	if typ == nil { return nil }
	if typ.Kind != TypeUnion || typ.Name != "" { return []*TypeRecord{typ} }
	var result []*TypeRecord
	for _, branch := range typ.Branches { result = append(result, flattenBranches(branch)...)}
	return result
}

func joinTypeIdentities(types []*TypeRecord) string { parts := make([]string, len(types)); for i, typ := range types { parts[i] = typ.Identity }; return fmt.Sprint(parts) }
func typeString(typ *TypeRecord) string { if typ == nil { return "" }; if typ.Name != "" { return typ.Name }; return typ.Identity }
func branchSpan(expr *ast.TypeExpr) lexer.Span { if expr == nil { return lexer.Span{} }; return expr.Span }
func firstNonEmpty(a, b string) string { if a != "" { return a }; return b }

func closingSpan(span lexer.Span) lexer.Span {
	if span.End > span.Start {
		return lexer.Span{Start: span.End - 1, End: span.End}
	}
	return span
}

func firstNonEmptySpan(spans ...lexer.Span) lexer.Span {
	for _, span := range spans {
		if !span.Empty() {
			return span
		}
	}
	return lexer.Span{}
}

func (r *resolver) validateUnionShape(typ *TypeRecord, span lexer.Span) error {
	if typ == nil { return nil }
	if typ.Kind == TypeUnion {
		leaves := objectLeaves(typ.Branches)
		for i := 0; i < len(leaves); i++ { for j := i + 1; j < len(leaves); j++ { if objectOverlap(leaves[i], leaves[j]) { typ.RequiresDiscriminator = true } } }
		if typ.RequiresDiscriminator { for _, leaf := range leaves { if leaf.Name == "" { return r.problem(DiagInvalidDiscriminator, PhaseValidation, span, "", "object union %s requires stable named branches", typeString(typ)) } } }
	}
	for _, arg := range typ.Args { if err := r.validateUnionShape(arg, span); err != nil { return err } }
	for _, branch := range typ.Branches { if err := r.validateUnionShape(branch, span); err != nil { return err } }
	return nil
}

func requiresDiscriminator(typ *TypeRecord) bool {
	for typ != nil && typ.Kind == TypeAlias {
		if typ.RequiresDiscriminator {
			return true
		}
		typ = typ.Underlying
	}
	return typ != nil && typ.Kind == TypeUnion && typ.RequiresDiscriminator
}

func objectLeaves(types []*TypeRecord) []*TypeRecord {
	var result []*TypeRecord
	var visit func(*TypeRecord)
	visit = func(typ *TypeRecord) {
		if typ == nil { return }
		if typ.Kind == TypeAlias {
			if typ.Underlying != nil && typ.Underlying.Kind == TypeUnion { visit(typ.Underlying); return }
			if acceptsObject(typ) { result = append(result, typ) }
			return
		}
		if typ.Kind == TypeUnion { for _, branch := range typ.Branches { visit(branch) }; return }
		if typ.Kind == TypeMap || typ.Kind == TypeStruct { result = append(result, typ) }
	}
	for _, typ := range types { visit(typ) }
	return result
}

func acceptsObject(typ *TypeRecord) bool {
	for typ != nil && typ.Kind == TypeAlias { typ = typ.Underlying }
	if typ == nil { return false }
	return typ.Kind == TypeMap || typ.Kind == TypeStruct || (typ.Kind == TypeUnion && len(objectLeaves(typ.Branches)) != 0)
}

func objectOverlap(a, b *TypeRecord) bool {
	a = unwrapAlias(a)
	b = unwrapAlias(b)
	if a == nil || b == nil { return false }
	return (a.Kind == TypeMap && b.Kind == TypeMap) || (a.Kind == TypeStruct && b.Kind == TypeStruct && a.Name == b.Name)
}

func typeDependencies(typ *TypeRecord) []string {
	seen := map[string]bool{}; var out []string
	var visit func(*TypeRecord)
	visit = func(t *TypeRecord) { if t == nil { return }; if t.Name != "" && !seen[t.Name] { seen[t.Name] = true; out = append(out, t.Name) }; for _, a := range t.Args { visit(a) }; for _, b := range t.Branches { visit(b) }; visit(t.Underlying) }
	visit(typ); return out
}

func isEnumUnderlying(typ *TypeRecord) bool {
	for typ != nil && typ.Kind == TypeAlias { typ = typ.Underlying }
	if typ == nil { return false }
	switch typ.Kind { case TypeString, TypeInt8, TypeInt16, TypeInt32, TypeInt64, TypeUint8, TypeUint16, TypeUint32, TypeUint64: return true }
	return false
}

func effectiveOptional(typ *TypeRecord) bool { for typ != nil && typ.Kind == TypeAlias { typ = typ.Underlying }; return typ != nil && typ.Kind == TypeOptional }

func invalidOptionalNested(typ *TypeRecord) bool {
	if typ == nil { return false }
	if typ.Kind == TypeAlias { return invalidOptionalNested(typ.Underlying) }
	if typ.Kind == TypeOptional { return effectiveOptional(typ.Args[0]) || invalidOptionalNested(typ.Args[0]) }
	if typ.Kind == TypeUnion { for _, b := range typ.Branches { if effectiveOptional(b) || invalidOptionalNested(b) { return true } } }
	for _, arg := range typ.Args { if effectiveOptional(arg) || invalidOptionalNested(arg) { return true } }
	return false
}

func unguardedSelfReference(typ *TypeRecord, self string) bool {
	var visit func(*TypeRecord, bool) bool
	visit = func(t *TypeRecord, guarded bool) bool {
		if t == nil { return false }
		if t.Kind == TypeAlias { return visit(t.Underlying, guarded) }
		if t.Kind == TypeStruct && t.Name == self { return !guarded }
		switch t.Kind {
		case TypeOptional, TypeArray, TypeMap: for _, a := range t.Args { if visit(a, true) { return true } }; return false
		case TypeUnion:
			hasNull := false; for _, b := range t.Branches { if b.Kind == TypeNull { hasNull = true } }
			for _, b := range t.Branches { if visit(b, guarded || hasNull) { return true } }; return false
		}
		for _, a := range t.Args { if visit(a, guarded) { return true } }
		return false
	}
	return visit(typ, false)
}

func containsStructType(typ *TypeRecord, name string) bool {
	if typ == nil { return false }
	if typ.Kind == TypeAlias { return containsStructType(typ.Underlying, name) }
	if typ.Kind == TypeStruct && typ.Name == name { return true }
	for _, arg := range typ.Args { if containsStructType(arg, name) { return true } }
	for _, branch := range typ.Branches { if containsStructType(branch, name) { return true } }
	return false
}
