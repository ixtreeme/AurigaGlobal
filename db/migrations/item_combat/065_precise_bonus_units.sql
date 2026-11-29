-- Native bonus registry extension. Catalog table/packet layouts stay compatible;
-- MilliPercent stores exact thousandths of one percentage point.
SET @auriga_precision_drops = (SELECT GROUP_CONCAT(CONCAT('DROP CONSTRAINT `',CONSTRAINT_NAME,'`') SEPARATOR ',')
 FROM information_schema.CHECK_CONSTRAINTS
 WHERE CONSTRAINT_SCHEMA='protos' AND TABLE_NAME='bonus_definition' AND CHECK_CLAUSE LIKE '%unit_kind%');
SET @auriga_precision_sql = CONCAT('ALTER TABLE protos.bonus_definition ',@auriga_precision_drops);
PREPARE auriga_precision_statement FROM @auriga_precision_sql;
EXECUTE auriga_precision_statement;
DEALLOCATE PREPARE auriga_precision_statement;
ALTER TABLE protos.bonus_definition
 ADD CONSTRAINT bonus_unit_precision CHECK(unit_kind BETWEEN 1 AND 4),
 ADD CONSTRAINT bonus_value_precision CHECK(
  (unit_kind=1 AND minimum_value>=-1000000000000000 AND maximum_value<=1000000000000000)
  OR (unit_kind IN (2,3) AND minimum_value>=-100000 AND maximum_value<=100000)
  OR (unit_kind=4 AND minimum_value>=-1000000 AND maximum_value<=1000000));
