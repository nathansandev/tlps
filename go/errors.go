package tlps

import (
	"errors"
	"fmt"
	"strings"

	"github.com/nathansandev/tlps/go/lexer"
)

// DiagnosticSeverity identifies the severity of a diagnostic record.
type DiagnosticSeverity string

const (
	SeverityError DiagnosticSeverity = "error"
)

// DiagnosticPhase identifies the operation that produced a diagnostic.
type DiagnosticPhase string

const (
	PhaseLexical    DiagnosticPhase = "lexical"
	PhaseSyntax     DiagnosticPhase = "syntax"
	PhaseResolution DiagnosticPhase = "resolution"
	PhaseInference  DiagnosticPhase = "inference"
	PhaseValidation DiagnosticPhase = "validation"
	PhaseConversion DiagnosticPhase = "conversion"
	PhaseEncoding   DiagnosticPhase = "encoding"
)

// DiagnosticCode is a stable machine-readable TLPS diagnostic identifier.
// Codes intentionally include the TLPS prefix so they remain unambiguous when
// serialized or logged outside a Go process.
type DiagnosticCode string

const (
	CodeInvalidUTF8            DiagnosticCode = "TLPS1001"
	CodeBOM                    DiagnosticCode = "TLPS1002"
	CodeNUL                    DiagnosticCode = "TLPS1003"
	CodeNonASCIIIdentifier     DiagnosticCode = "TLPS1004"
	CodeUnterminatedString     DiagnosticCode = "TLPS1005"
	CodeUnterminatedComment    DiagnosticCode = "TLPS1006"
	CodeUnescapedControl       DiagnosticCode = "TLPS1007"
	CodeInvalidStringUTF8      DiagnosticCode = "TLPS1008"
	CodeTruncatedEscape        DiagnosticCode = "TLPS1009"
	CodeTruncatedNumericEscape DiagnosticCode = "TLPS1010"
	CodeInvalidNumericEscape   DiagnosticCode = "TLPS1011"
	CodeNonScalarEscape        DiagnosticCode = "TLPS1012"
	CodeUnknownEscape          DiagnosticCode = "TLPS1013"
	CodeInvalidNumber          DiagnosticCode = "TLPS1014"

	CodeSyntax             DiagnosticCode = "TLPS2001"
	CodeInvalidDeclaration DiagnosticCode = "TLPS2002"
	CodeInvalidValue       DiagnosticCode = "TLPS2003"
	CodeInvalidObjectKey   DiagnosticCode = "TLPS2004"

	CodeDuplicateDeclaration DiagnosticCode = "TLPS3001"
	CodeDuplicateField       DiagnosticCode = "TLPS3002"
	CodeDuplicateKey         DiagnosticCode = "TLPS3003"
	CodeDuplicateEnumMember  DiagnosticCode = "TLPS3004"
	CodeDuplicateUnionBranch DiagnosticCode = "TLPS3005"
	CodeStructConstConflict  DiagnosticCode = "TLPS3006"

	CodeUnknownType      DiagnosticCode = "TLPS4001"
	CodeUnknownStruct    DiagnosticCode = "TLPS4002"
	CodeUnknownReference DiagnosticCode = "TLPS4003"
	CodeDefaultTarget    DiagnosticCode = "TLPS4004"
	CodeReservedName     DiagnosticCode = "TLPS4005"

	CodeInference      DiagnosticCode = "TLPS5001"
	CodeEmptyInference DiagnosticCode = "TLPS5002"
	CodeTypeArity      DiagnosticCode = "TLPS5003"

	CodeTypeMismatch         DiagnosticCode = "TLPS6001"
	CodeNumericRange         DiagnosticCode = "TLPS6002"
	CodeStructFieldState     DiagnosticCode = "TLPS6003"
	CodeMissingRequiredField DiagnosticCode = "TLPS6004"
	CodeRecursion            DiagnosticCode = "TLPS6005"
	CodeEnum                 DiagnosticCode = "TLPS6006"
	CodeUnionNoMatch         DiagnosticCode = "TLPS6007"
	CodeUnionAmbiguous       DiagnosticCode = "TLPS6008"
	CodeDiscriminator        DiagnosticCode = "TLPS6009"
	CodeInvalidOptional      DiagnosticCode = "TLPS6010"

	CodeLimit           DiagnosticCode = "TLPS7001"
	CodeInputLimit      DiagnosticCode = "TLPS7002"
	CodeTokenLimit      DiagnosticCode = "TLPS7003"
	CodeOutputLimit     DiagnosticCode = "TLPS7004"
	CodeDiagnosticLimit DiagnosticCode = "TLPS7005"
	CodeValidationLimit DiagnosticCode = "TLPS7006"
	CodeUnionLimit      DiagnosticCode = "TLPS7007"
	CodeReferenceLimit  DiagnosticCode = "TLPS7008"

	CodeCycle               DiagnosticCode = "TLPS8001"
	CodeEncoding            DiagnosticCode = "TLPS8002"
	CodeWriter              DiagnosticCode = "TLPS8003"
	CodeDiagnosticTruncated DiagnosticCode = "TLPS9001"
)

// String returns the serialized code.
func (c DiagnosticCode) String() string { return string(c) }

// Numeric returns the numeric portion of a TLPS code.
func (c DiagnosticCode) Numeric() int {
	if len(c) < 5 || c[:4] != "TLPS" {
		return 0
	}
	var value int
	for _, r := range c[4:] {
		if r < '0' || r > '9' {
			return 0
		}
		value = value*10 + int(r-'0')
	}
	return value
}

// RelatedSpan is a bounded secondary source location associated with a
// diagnostic, such as the first declaration in a duplicate-name error.
type RelatedSpan struct {
	Span  SourceSpan
	Label string
}

// Diagnostic is the stable machine-readable form of a reported problem.
// PrimarySpan and Span contain the same primary half-open range. Span is kept
// as a short ergonomic alias for callers that do not need the longer name.
type Diagnostic struct {
	Code         DiagnosticCode
	Severity     DiagnosticSeverity
	Phase        DiagnosticPhase
	Message      string
	PrimarySpan  SourceSpan
	Span         SourceSpan
	Line         int
	Column       int
	Path         string
	Origin       string
	Related      []RelatedSpan
	RelatedSpans []RelatedSpan
	Cause        error
}

// IsTruncation reports whether the diagnostic indicates that accumulation was
// stopped at the configured diagnostic limit.
func (d Diagnostic) IsTruncation() bool { return d.Code == CodeDiagnosticTruncated }

// Diagnostics extracts immutable diagnostic records from an error. The result
// is always a defensive copy and is empty for ordinary non-diagnostic errors.
func Diagnostics(err error) []Diagnostic {
	if err == nil {
		return nil
	}
	if carrier, ok := err.(interface{ Diagnostics() []Diagnostic }); ok {
		return copyDiagnostics(carrier.Diagnostics())
	}
	var diagnosticErr *DiagnosticError
	if errors.As(err, &diagnosticErr) {
		return []Diagnostic{diagnosticErr.Diagnostic()}
	}
	return nil
}

func copyDiagnostics(source []Diagnostic) []Diagnostic {
	if source == nil {
		return nil
	}
	result := make([]Diagnostic, len(source))
	for i, diagnostic := range source {
		result[i] = diagnostic
		result[i].Related = append([]RelatedSpan(nil), diagnostic.Related...)
		result[i].RelatedSpans = append([]RelatedSpan(nil), diagnostic.RelatedSpans...)
	}
	return result
}

// DiagnosticOf extracts the primary diagnostic from an error. Aggregated parser
// errors may select a preferred primary while Diagnostics preserves discovery
// order for the complete record list.
func DiagnosticOf(err error) (Diagnostic, bool) {
	if carrier, ok := err.(interface {
		primaryDiagnostic() (Diagnostic, bool)
	}); ok {
		if diagnostic, ok := carrier.primaryDiagnostic(); ok {
			return diagnostic, true
		}
	}
	diagnostics := Diagnostics(err)
	if len(diagnostics) == 0 {
		return Diagnostic{}, false
	}
	return diagnostics[0], true
}

// DiagnosticError is the positional error implementation used by parsing and
// typed conversion. Its structured record is available through Diagnostic.
type DiagnosticError struct {
	pos      lexer.Position
	span     SourceSpan
	msg      string
	context  string
	cause    error
	code     DiagnosticCode
	phase    DiagnosticPhase
	path     string
	origin   string
	related  []RelatedSpan
	severity DiagnosticSeverity
}

// Diagnostic is the structured representation of this error.
func (e *DiagnosticError) Diagnostic() Diagnostic {
	if e == nil {
		return Diagnostic{}
	}
	span := e.span
	if span == (SourceSpan{}) {
		span = pointSpan(e.pos)
	}
	code := e.code
	phase := e.phase
	if code == "" || phase == "" {
		inferredCode, inferredPhase := inferDiagnosticMetadata(e.cause, e.msg)
		if code == "" {
			code = inferredCode
		}
		if phase == "" {
			phase = inferredPhase
		}
	}
	severity := e.severity
	if severity == "" {
		severity = SeverityError
	}
	related := append([]RelatedSpan(nil), e.related...)
	return Diagnostic{
		Code:         code,
		Severity:     severity,
		Phase:        phase,
		Message:      e.msg,
		PrimarySpan:  span,
		Span:         span,
		Line:         span.Start.Line,
		Column:       span.Start.Column,
		Path:         e.path,
		Origin:       e.origin,
		Related:      related,
		RelatedSpans: append([]RelatedSpan(nil), related...),
		Cause:        e.cause,
	}
}

// Error returns the stable human-readable rendering, including source context
// when a source position is available.
func (e *DiagnosticError) Error() string {
	if e == nil {
		return "tlps: <nil diagnostic>"
	}
	message := e.msg
	if e.pos.Line > 0 {
		if e.context != "" {
			return fmt.Sprintf("tlps: %s: %s\n\n%s", e.pos, message, e.context)
		}
		return fmt.Sprintf("tlps: %s: %s", e.pos, message)
	}
	if strings.HasPrefix(message, "tlps: ") {
		return message
	}
	return "tlps: " + message
}

// Unwrap exposes the underlying cause so errors.Is can match it.
func (e *DiagnosticError) Unwrap() error {
	if e == nil {
		return nil
	}
	return e.cause
}

// Diagnostics implements the internal diagnostic carrier interface.
func (e *DiagnosticError) Diagnostics() []Diagnostic {
	if e == nil {
		return nil
	}
	return []Diagnostic{e.Diagnostic()}
}

// decodeError remains the internal name used throughout the parser.
type decodeError = DiagnosticError

// diagnosticMetadata maps the stable cause and message vocabulary to the
// public code and phase registry.
func inferDiagnosticMetadata(cause error, message string) (DiagnosticCode, DiagnosticPhase) {
	if cause != nil {
		switch {
		case errors.Is(cause, ErrDuplicateStructDefinition), errors.Is(cause, ErrDuplicateDeclaration):
			return CodeDuplicateDeclaration, PhaseResolution
		case errors.Is(cause, ErrDuplicateField):
			return CodeDuplicateField, PhaseValidation
		case errors.Is(cause, ErrDuplicateKey):
			return CodeDuplicateKey, PhaseValidation
		case errors.Is(cause, ErrDuplicateEnumMember):
			return CodeDuplicateEnumMember, PhaseValidation
		case errors.Is(cause, ErrStructConstConflict):
			return CodeStructConstConflict, PhaseResolution
		case errors.Is(cause, ErrDuplicateBranch):
			return CodeDuplicateUnionBranch, PhaseResolution
		case errors.Is(cause, ErrUnknownType):
			return CodeUnknownType, PhaseResolution
		case errors.Is(cause, ErrUnknownReference):
			return CodeUnknownReference, PhaseResolution
		case errors.Is(cause, ErrReservedName):
			return CodeReservedName, PhaseResolution
		case errors.Is(cause, ErrDefaultTarget):
			return CodeDefaultTarget, PhaseResolution
		case errors.Is(cause, ErrDefaultNotFinal):
			return CodeDefaultTarget, PhaseResolution
		case errors.Is(cause, ErrUnknownStruct):
			return CodeUnknownStruct, PhaseResolution
		case errors.Is(cause, ErrUnknownField):
			return CodeInvalidObjectKey, PhaseValidation
		case errors.Is(cause, ErrTypeDepth):
			return CodeLimit, PhaseResolution
		case errors.Is(cause, ErrEmptyInference):
			return CodeEmptyInference, PhaseInference
		case errors.Is(cause, ErrTypeArity):
			return CodeTypeArity, PhaseSyntax
		case errors.Is(cause, ErrTypeMismatch):
			return CodeTypeMismatch, PhaseValidation
		case errors.Is(cause, ErrNumericRange):
			return CodeNumericRange, PhaseValidation
		case errors.Is(cause, ErrInvalidOptional), errors.Is(cause, ErrInvalidOptionalDefault):
			return CodeInvalidOptional, PhaseValidation
		case errors.Is(cause, ErrAmbiguousType):
			return CodeUnionAmbiguous, PhaseValidation
		case errors.Is(cause, ErrMissingRequiredField):
			return CodeMissingRequiredField, PhaseValidation
		case errors.Is(cause, ErrUnguardedRecursion):
			return CodeRecursion, PhaseValidation
		case errors.Is(cause, ErrUnionNoMatch):
			return CodeUnionNoMatch, PhaseValidation
		case errors.Is(cause, ErrInvalidDiscriminator), errors.Is(cause, ErrUnknownDiscriminator), errors.Is(cause, ErrDiscriminatorMismatch):
			return CodeDiscriminator, PhaseValidation
		case errors.Is(cause, ErrDiagnosticLimit):
			return CodeDiagnosticTruncated, PhaseValidation
		}
	}
	lower := strings.ToLower(message)
	switch {
	case strings.Contains(lower, "invalid utf-8 in string"):
		return CodeInvalidStringUTF8, PhaseLexical
	case strings.Contains(lower, "invalid utf-8"):
		return CodeInvalidUTF8, PhaseLexical
	case strings.Contains(lower, "byte order mark"):
		return CodeBOM, PhaseLexical
	case strings.Contains(lower, "nul character"):
		return CodeNUL, PhaseLexical
	case strings.Contains(lower, "non-ascii identifier"):
		return CodeNonASCIIIdentifier, PhaseLexical
	case strings.Contains(lower, "unterminated string"):
		return CodeUnterminatedString, PhaseLexical
	case strings.Contains(lower, "unterminated block comment"):
		return CodeUnterminatedComment, PhaseLexical
	case strings.Contains(lower, "unescaped control"):
		return CodeUnescapedControl, PhaseLexical
	case strings.Contains(lower, "truncated numeric escape"):
		return CodeTruncatedNumericEscape, PhaseLexical
	case strings.Contains(lower, "invalid numeric escape"):
		return CodeInvalidNumericEscape, PhaseLexical
	case strings.Contains(lower, "unicode scalar"):
		return CodeNonScalarEscape, PhaseLexical
	case strings.Contains(lower, "truncated escape"):
		return CodeTruncatedEscape, PhaseLexical
	case strings.Contains(lower, "unknown escape"):
		return CodeUnknownEscape, PhaseLexical
	case strings.Contains(lower, "invalid number"):
		return CodeInvalidNumber, PhaseLexical
	case strings.Contains(lower, "input exceeds"):
		return CodeInputLimit, PhaseSyntax
	case strings.Contains(lower, "token limit"):
		return CodeTokenLimit, PhaseSyntax
	case strings.Contains(lower, "output") && strings.Contains(lower, "limit"):
		return CodeOutputLimit, PhaseEncoding
	case strings.Contains(lower, "diagnostic") && strings.Contains(lower, "limit"):
		return CodeDiagnosticLimit, PhaseSyntax
	case strings.Contains(lower, "validation work"):
		return CodeValidationLimit, PhaseValidation
	case strings.Contains(lower, "union work"):
		return CodeUnionLimit, PhaseValidation
	case strings.Contains(lower, "reference work"):
		return CodeReferenceLimit, PhaseResolution
	case strings.Contains(lower, "got illegal (\"+\")"), strings.Contains(lower, "got illegal (\".\")"):
		return CodeInvalidNumber, PhaseLexical
	case strings.Contains(lower, "expected literal value"):
		return CodeInvalidValue, PhaseSyntax
	case strings.Contains(lower, "expected map key"):
		return CodeInvalidObjectKey, PhaseSyntax
	case strings.Contains(lower, "limit exceeded") || strings.Contains(lower, "exceeds configured limit") || strings.Contains(lower, "maximum value"):
		return CodeLimit, phaseForLimitMessage(lower)
	case strings.Contains(lower, "cannot marshal cyclic") || strings.Contains(lower, "cyclic"):
		return CodeCycle, PhaseEncoding
	case strings.Contains(lower, "marshal") || strings.Contains(lower, "encode") || strings.Contains(lower, "writer"):
		return CodeEncoding, PhaseEncoding
	case strings.Contains(lower, "unknown type") || strings.Contains(lower, "constructor"):
		return CodeUnknownType, PhaseResolution
	case strings.Contains(lower, "default target") || strings.Contains(lower, "reference"):
		return CodeUnknownReference, PhaseResolution
	case strings.Contains(lower, "empty array") || strings.Contains(lower, "empty map"):
		return CodeEmptyInference, PhaseInference
	case strings.Contains(lower, "does not fit") || strings.Contains(lower, "not an integer") || strings.Contains(lower, "outside") || strings.Contains(lower, "represented as float"):
		return CodeNumericRange, PhaseValidation
	case strings.Contains(lower, "matches multiple"):
		return CodeUnionAmbiguous, PhaseValidation
	case strings.Contains(lower, "match") && strings.Contains(lower, "branch"):
		return CodeUnionNoMatch, PhaseValidation
	case strings.Contains(lower, "required field"):
		return CodeMissingRequiredField, PhaseValidation
	case strings.Contains(lower, "recursion") || strings.Contains(lower, "self-reference"):
		return CodeRecursion, PhaseValidation
	case strings.Contains(lower, "expected"):
		return CodeSyntax, PhaseSyntax
	default:
		return CodeSyntax, PhaseSyntax
	}
}

func phaseForLimitMessage(message string) DiagnosticPhase {
	switch {
	case strings.Contains(message, "canonical"), strings.Contains(message, "output"):
		return PhaseEncoding
	case strings.Contains(message, "conversion"):
		return PhaseConversion
	case strings.Contains(message, "type"):
		return PhaseResolution
	default:
		return PhaseSyntax
	}
}

func inputLimitDiagnostic() error {
	return &DiagnosticError{
		msg:      "input exceeds configured limit",
		code:     CodeInputLimit,
		phase:    PhaseSyntax,
		origin:   "limit",
		severity: SeverityError,
	}
}

func outputLimitDiagnostic() error {
	return &DiagnosticError{
		msg:      "output byte limit exceeded",
		code:     CodeOutputLimit,
		phase:    PhaseEncoding,
		origin:   "encoder",
		severity: SeverityError,
	}
}

func encodingDiagnostic(err error) error {
	if err == nil {
		return nil
	}
	if _, ok := DiagnosticOf(err); ok {
		return err
	}
	message := strings.TrimPrefix(err.Error(), "tlps: ")
	return &DiagnosticError{
		msg:      message,
		cause:    err,
		code:     CodeEncoding,
		phase:    PhaseEncoding,
		origin:   "encoder",
		severity: SeverityError,
	}
}

func writerDiagnostic(err error) error {
	if err == nil {
		return nil
	}
	if _, ok := DiagnosticOf(err); ok {
		return err
	}
	return &DiagnosticError{
		msg:      err.Error(),
		cause:    err,
		code:     CodeWriter,
		phase:    PhaseEncoding,
		origin:   "encoder",
		severity: SeverityError,
	}
}

// Matching errors for struct validation. These wrap the structural reason
// for a parse failure so callers (and tests) can identify the issue with
// errors.Is() without scraping the human-readable error message.
//
// The full error string still includes the source position and a snippet
// of the offending line via decodeError.
var (
	// ErrDuplicateStructDefinition: a struct with the same name was
	// declared more than once in the same file.
	ErrDuplicateStructDefinition = errors.New("duplicate struct definition")

	// ErrDuplicateField: a struct defines the same field twice.
	ErrDuplicateField = errors.New("duplicate field in struct definition")

	// ErrUnknownField: an instantiation references a field that is not
	// declared in the struct schema.
	ErrUnknownField = errors.New("field not defined in struct")

	// ErrUnknownStruct: an instantiation references a struct that has
	// not been defined (or is defined later in the file; references are
	// backward-only).
	ErrUnknownStruct = errors.New("unknown struct type")

	// ErrStructConstConflict: a struct shares its name with a const
	// declared in the same file (in either order).
	ErrStructConstConflict = errors.New("name conflicts with struct/const")

	ErrDuplicateKey         = errors.New("duplicate object key")
	ErrDuplicateDeclaration = errors.New("duplicate declaration")
	ErrDuplicateEnumMember  = errors.New("duplicate enum member")

	ErrUnknownType            = errors.New("unknown type")
	ErrUnknownReference       = errors.New("unknown constant reference")
	ErrReservedName           = errors.New("reserved declaration name")
	ErrTypeArity              = errors.New("invalid type argument arity")
	ErrTypeDepth              = errors.New("type expression depth exceeded")
	ErrTypeMismatch           = errors.New("type mismatch")
	ErrNumericRange           = errors.New("numeric range error")
	ErrEmptyInference         = errors.New("empty collection requires contextual type")
	ErrInvalidOptional        = errors.New("invalid optional type placement")
	ErrInvalidOptionalDefault = errors.New("optional field cannot have a default")
	ErrAmbiguousType          = errors.New("ambiguous type")
	ErrMissingRequiredField   = errors.New("missing required struct field")
	ErrUnguardedRecursion     = errors.New("unguarded recursive struct reference")
	ErrDuplicateBranch        = errors.New("duplicate union branch")
	ErrUnionNoMatch           = errors.New("union has no matching branch")
	ErrInvalidDiscriminator   = errors.New("invalid union discriminator")
	ErrUnknownDiscriminator   = errors.New("unknown union discriminator branch")
	ErrDiscriminatorMismatch  = errors.New("union discriminator does not match value")
	ErrDiagnosticLimit        = errors.New("diagnostic limit exceeded")
	ErrDefaultTarget          = errors.New("invalid default target")
	ErrDefaultNotFinal        = errors.New("default declaration is not final")
)
