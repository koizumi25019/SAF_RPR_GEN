module reconverge_mffc(a, b, c, d, e, n, o);
	input  a, b, c, d, e;
	output n, o;
	wire   a, b, c, d, e, f, i, j, k, n, o;

	INV  G1 ( .A(c), .Z(f) );
	AND2 G2 ( .A(b), .B(f), .Z(i) );
	AND2 G3 ( .A(f), .B(d), .Z(j) );
	OR2  G4 ( .A(i), .B(j), .Z(k) );
	AND2 G5 ( .A(a), .B(k), .Z(n) );
	AND2 G6 ( .A(k), .B(e), .Z(o) );

endmodule
